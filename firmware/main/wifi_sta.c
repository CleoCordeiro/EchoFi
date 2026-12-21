#include "wifi_sta.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"

#include "schedule.h"

static const char *TAG = "wifi";

/* ECHOFI_WIFI_SSID_ENV/ECHOFI_WIFI_PASSWORD_ENV vêm do ambiente (ver
 * main/CMakeLists.txt). Sem elas, usa o Kconfig. */
#ifdef ECHOFI_HAS_WIFI_ENV
#include "echofi_wifi_env.h"
#endif
#if defined(ECHOFI_WIFI_SSID_ENV) && defined(ECHOFI_WIFI_PASSWORD_ENV)
#define ECHOFI_WIFI_SSID     ECHOFI_WIFI_SSID_ENV
#define ECHOFI_WIFI_PASSWORD ECHOFI_WIFI_PASSWORD_ENV
#else
#define ECHOFI_WIFI_SSID     CONFIG_ECHOFI_WIFI_SSID
#define ECHOFI_WIFI_PASSWORD CONFIG_ECHOFI_WIFI_PASSWORD
#endif

#define CONNECTED_BIT BIT0
#define FAIL_BIT      BIT1
#define SYNC_MAX_AGE_S (6 * 3600)

static RTC_DATA_ATTR struct {
    bool valid;
    uint8_t channel;
    uint8_t bssid[6];
    time_t last_sync;
} s_rtc;

static EventGroupHandle_t s_events;
static esp_netif_t *s_netif;
static int s_retry;
static char s_ip[16] = "";
static bool s_started;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry < CONFIG_ECHOFI_MAXIMUM_RETRY) {
            s_retry++;
            if (s_retry == 2) s_rtc.valid = false; /* cache pode estar velho: volta a escanear */
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_events, FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *) data;
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&e->ip_info.ip));
        s_retry = 0;
        xEventGroupSetBits(s_events, CONNECTED_BIT);
    }
}

bool wifi_sta_connect(void)
{
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_event, NULL));

    wifi_config_t cfg = {
        .sta = {
            .ssid = ECHOFI_WIFI_SSID,
            .password = ECHOFI_WIFI_PASSWORD,
            .threshold.authmode = strlen(ECHOFI_WIFI_PASSWORD) == 0 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK,
            .scan_method = WIFI_FAST_SCAN,
        },
    };
    if (s_rtc.valid) {
        cfg.sta.channel = s_rtc.channel;
        memcpy(cfg.sta.bssid, s_rtc.bssid, 6);
        cfg.sta.bssid_set = true;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;

    EventBits_t bits = xEventGroupWaitBits(s_events, CONNECTED_BIT | FAIL_BIT, pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(CONFIG_ECHOFI_WIFI_TIMEOUT_S * 1000));
    if (!(bits & CONNECTED_BIT)) {
        s_rtc.valid = false;
        ESP_LOGW(TAG, "não conectou ao Wi-Fi");
        return false;
    }

    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s_rtc.valid = true;
        s_rtc.channel = ap.primary;
        memcpy(s_rtc.bssid, ap.bssid, 6);
    }
    ESP_LOGI(TAG, "conectado, IP %s", s_ip);
    return true;
}

void wifi_sta_sync_time_if_needed(void)
{
    time_t now = time(NULL);
    bool fresh = schedule_time_is_valid(now) && s_rtc.last_sync != 0 &&
                 (now - s_rtc.last_sync) >= 0 && (now - s_rtc.last_sync) < SYNC_MAX_AGE_S;
    if (fresh) return;

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_ECHOFI_NTP_SERVER);
    if (esp_netif_sntp_init(&cfg) != ESP_OK) return;
    if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) == ESP_OK) {
        s_rtc.last_sync = time(NULL);
        ESP_LOGI(TAG, "relógio acertado por NTP");
    } else {
        ESP_LOGW(TAG, "NTP não respondeu");
    }
    esp_netif_sntp_deinit();
}

const char *wifi_sta_ip_str(void) { return s_ip; }

void wifi_sta_stop(void)
{
    if (!s_started) return;
    esp_wifi_stop();
    s_started = false;
}
