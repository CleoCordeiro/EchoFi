/* EchoFi: ciclo de verificação da porta com câmera + deep sleep.
 *
 * A cada CONFIG_ECHOFI_CHECK_INTERVAL_S (10 min) a placa acorda e:
 *   1. Se estiver na janela sem verificação (1h–6h), dorme direto até as 6h.
 *   2. Conecta no Wi-Fi e pergunta ao ar (controle local) se está ligado.
 *      Desligado: volta a dormir.
 *   3. Ligado: tira uma foto e a rede neural decide porta aberta/fechada.
 *      Aberta: toca o aviso, dorme CONFIG_ECHOFI_RECHECK_DELAY_S (3 min) e
 *      tira outra foto; ainda aberta: desliga o ar.
 * Qualquer dúvida (escuro, rede incerta, sem modelo, falha no ar) = não
 * desliga nada. */
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "nvs_flash.h"

#include "air_control.h"
#include "alert_audio.h"
#include "door_detector.h"
#include "schedule.h"
#include "setup_server.h"
#include "wifi_sta.h"

static const char *TAG = "echofi";

enum { PHASE_NORMAL = 0, PHASE_RECHECK = 1 };

static RTC_DATA_ATTR struct {
    uint8_t phase;
    uint8_t off_retries;
} s_rtc;

static void sleep_for(uint32_t seconds)
{
    wifi_sta_stop();
    ESP_LOGI(TAG, "deep sleep por %u s", (unsigned) seconds);
    esp_deep_sleep((uint64_t) seconds * 1000000ULL);
}

static uint32_t next_normal_sleep(void)
{
    time_t now = time(NULL);
    if (!schedule_time_is_valid(now)) return CONFIG_ECHOFI_CHECK_INTERVAL_S;
    return schedule_next_sleep_s(now, CONFIG_ECHOFI_CHECK_INTERVAL_S,
                                 CONFIG_ECHOFI_QUIET_START_H, CONFIG_ECHOFI_QUIET_END_H);
}

static bool in_quiet_now(void)
{
    time_t now = time(NULL);
    return schedule_time_is_valid(now) &&
           schedule_in_quiet(now, CONFIG_ECHOFI_QUIET_START_H, CONFIG_ECHOFI_QUIET_END_H);
}

static void log_result(const door_result_t *r)
{
    ESP_LOGI(TAG, "porta: %s (p_aberta=%.2f, brilho=%d%s%s)", door_state_name(r->state),
             r->p_open, r->brightness, r->why[0] ? ", " : "", r->why);
}

static void cycle_normal(void)
{
    air_power_t air = air_get_power();
    if (air != AIR_ON) {
        ESP_LOGI(TAG, "ar %s: nada a fazer", air == AIR_OFF ? "desligado" : "inalcançável");
        sleep_for(next_normal_sleep());
    }

    door_result_t r;
    door_detector_observe_once(&r);
    log_result(&r);
    if (r.state == DOOR_OPEN) {
        alert_audio_play();
        s_rtc.phase = PHASE_RECHECK;
        s_rtc.off_retries = 0;
        sleep_for(CONFIG_ECHOFI_RECHECK_DELAY_S);
    }
    sleep_for(next_normal_sleep());
}

static void cycle_recheck(void)
{
    if (air_get_power() == AIR_OFF) {
        ESP_LOGI(TAG, "o ar já foi desligado");
        s_rtc.phase = PHASE_NORMAL;
        sleep_for(next_normal_sleep());
    }

    door_result_t r;
    door_detector_observe_once(&r);
    log_result(&r);
    if (r.state != DOOR_OPEN) {
        s_rtc.phase = PHASE_NORMAL;
        sleep_for(next_normal_sleep());
    }

    if (air_turn_off()) {
        ESP_LOGI(TAG, "ar desligado (porta continuou aberta)");
        s_rtc.phase = PHASE_NORMAL;
        sleep_for(next_normal_sleep());
    }
    if (++s_rtc.off_retries < CONFIG_ECHOFI_OFF_RETRIES) {
        ESP_LOGW(TAG, "não consegui desligar o ar, tento de novo em 60 s");
        sleep_for(60);
    }
    ESP_LOGE(TAG, "desisti de desligar o ar depois de %d tentativas", CONFIG_ECHOFI_OFF_RETRIES);
    s_rtc.phase = PHASE_NORMAL;
    sleep_for(next_normal_sleep());
}

void app_main(void)
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);

    setenv("TZ", CONFIG_ECHOFI_TIMEZONE, 1);
    tzset();

    bool from_sleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
    esp_reset_reason_t reset = esp_reset_reason();
    bool manual_start = !from_sleep && (reset == ESP_RST_POWERON || reset == ESP_RST_EXT || reset == ESP_RST_SW);

    door_detector_init();

    /* Janela sem verificação: nem liga o Wi-Fi (só em retomada normal). */
    if (s_rtc.phase == PHASE_NORMAL && in_quiet_now()) {
        sleep_for(schedule_seconds_until_hour(time(NULL), CONFIG_ECHOFI_QUIET_END_H));
    }

    if (!wifi_sta_connect()) {
        sleep_for(s_rtc.phase == PHASE_RECHECK ? 60 : CONFIG_ECHOFI_CHECK_INTERVAL_S);
    }
    wifi_sta_sync_time_if_needed();

    if (manual_start && CONFIG_ECHOFI_SETUP_WINDOW_S > 0) {
        ESP_LOGI(TAG, "Configuração em http://%s/", wifi_sta_ip_str());
        setup_server_run(CONFIG_ECHOFI_SETUP_WINDOW_S);
    }

#if CONFIG_ECHOFI_AIR_SELFTEST
    if (manual_start) {
        air_power_t p = air_get_power();
        ESP_LOGW(TAG, "AUTOTESTE do ar: estado lido = %d (1 ligado, 0 desligado, -1 erro)", (int) p);
        if (p == AIR_ON) {
            bool ok = air_turn_off();
            ESP_LOGW(TAG, "AUTOTESTE do ar: desligar %s", ok ? "OK (confirmado)" : "FALHOU");
        }
    }
#endif

    if (s_rtc.phase == PHASE_NORMAL && in_quiet_now()) {
        sleep_for(schedule_seconds_until_hour(time(NULL), CONFIG_ECHOFI_QUIET_END_H));
    }

    if (s_rtc.phase == PHASE_RECHECK) {
        cycle_recheck();
    } else {
        cycle_normal();
    }
}
