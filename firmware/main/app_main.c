/* EchoFi — Fase 1: firmware básico de coleta de CSI.
 *
 * Conecta no Wi-Fi, faz ping constante no roteador (o tráfego que carrega o
 * CSI) e imprime cada amostra de CSI na console serial, para gravação e
 * rotulagem do lado do PC (veja tools/collect.py).
 *
 * As fases seguintes (detector de movimento/presença, classificador da
 * porta, automação e controle local do ar) entram por cima deste firmware
 * básico, sem precisar refazer esta parte.
 */
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs_flash.h"

#include "ping/ping_sock.h"

#include "csi_capture.h"

static const char *TAG = "echofi";

/* ECHOFI_WIFI_SSID_ENV/ECHOFI_WIFI_PASSWORD_ENV vêm do ambiente (ver
 * main/CMakeLists.txt), quando ECHOFI_WIFI_SSID e ECHOFI_WIFI_PASSWORD
 * estão exportadas no shell de quem builda. Sem elas, usa o Kconfig
 * (idf.py menuconfig > EchoFi) normalmente. */
#if defined(ECHOFI_WIFI_SSID_ENV) && defined(ECHOFI_WIFI_PASSWORD_ENV)
#define ECHOFI_WIFI_SSID     ECHOFI_WIFI_SSID_ENV
#define ECHOFI_WIFI_PASSWORD ECHOFI_WIFI_PASSWORD_ENV
#else
#define ECHOFI_WIFI_SSID     CONFIG_ECHOFI_WIFI_SSID
#define ECHOFI_WIFI_PASSWORD CONFIG_ECHOFI_WIFI_PASSWORD
#endif

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_sta_netif;
static int s_retry_num = 0;

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_num < CONFIG_ECHOFI_MAXIMUM_RETRY) {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGW(TAG, "Wi-Fi caiu, tentativa %d de %d", s_retry_num, CONFIG_ECHOFI_MAXIMUM_RETRY);
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *) data;
        ESP_LOGI(TAG, "Conectado, IP: " IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_num = 0;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

/* Liga a interface Wi-Fi em modo estação e espera a conexão (ou falhar
 * CONFIG_ECHOFI_MAXIMUM_RETRY vezes). Retorna true se conseguiu IP. */
static bool wifi_connect(void)
{
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi_event, NULL));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = ECHOFI_WIFI_SSID,
            .password = ECHOFI_WIFI_PASSWORD,
            .threshold.authmode = strlen(ECHOFI_WIFI_PASSWORD) == 0
                                       ? WIFI_AUTH_OPEN
                                       : WIFI_AUTH_WPA2_PSK,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                            pdFALSE, pdFALSE, portMAX_DELAY);
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

/* Fica pingando o roteador em intervalos curtos (CONFIG_ECHOFI_PING_INTERVAL_MS).
 * Não nos importa a resposta do ping em si — só queremos gerar tráfego
 * regular, que é o que faz o rádio do ESP32 receber pacotes e entregar CSI
 * para o callback registrado em csi_capture_start(). */
static void start_router_ping(void)
{
    esp_netif_ip_info_t ip_info;
    if (esp_netif_get_ip_info(s_sta_netif, &ip_info) != ESP_OK || ip_info.gw.addr == 0) {
        ESP_LOGE(TAG, "Sem IP do roteador (gateway); não é possível gerar o tráfego de ping");
        return;
    }

    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.target_addr = (ip_addr_t) IPADDR4_INIT(ip_info.gw.addr);
    config.interval_ms = CONFIG_ECHOFI_PING_INTERVAL_MS;
    config.count = ESP_PING_COUNT_INFINITE;

    esp_ping_handle_t ping;
    esp_ping_callbacks_t cbs = {0};
    ESP_ERROR_CHECK(esp_ping_new_session(&config, &cbs, &ping));
    ESP_ERROR_CHECK(esp_ping_start(ping));

    ESP_LOGI(TAG, "Pingando o roteador a cada %d ms", CONFIG_ECHOFI_PING_INTERVAL_MS);
}

void app_main(void)
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    if (!wifi_connect()) {
        ESP_LOGE(TAG, "Não conectou ao Wi-Fi depois de %d tentativas. Confira SSID/senha "
                       "(idf.py menuconfig > EchoFi) e reinicie.",
                 CONFIG_ECHOFI_MAXIMUM_RETRY);
        return;
    }

    ESP_ERROR_CHECK(csi_capture_start());
    start_router_ping();

    ESP_LOGI(TAG, "Pronto. Cada linha \"CSI,...\" na serial é uma amostra.");
}
