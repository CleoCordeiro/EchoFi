/* EchoFi: ciclo de verificação da porta com câmera + deep sleep.
 *
 * A cada CONFIG_ECHOFI_CHECK_INTERVAL_S (10 min, ajustável) a placa acorda e:
 *   1. Se estiver na janela sem verificação (1h–6h), dorme direto até as 6h.
 *   2. Conecta no Wi-Fi e pergunta ao ar (controle local) se está ligado.
 *      Desligado: volta a dormir.
 *   3. Ligado: tira uma foto e a rede neural decide porta aberta/fechada.
 *      Aberta: toca o aviso, dorme o tempo de espera (3 min) e
 *      tira outra foto; ainda aberta: desliga o ar.
 * Qualquer dúvida (escuro, rede incerta, sem modelo, falha no ar) = não
 * desliga nada. */
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "nvs_flash.h"

#include "air_control.h"
#include "alert_audio.h"
#include "config.h"
#include "portal.h"
#include "door_detector.h"
#include "schedule.h"
#include "setup_server.h"
#include "wifi_sta.h"

static const char *TAG = "echofi";

enum { PHASE_NORMAL = 0, PHASE_RECHECK = 1 };

static RTC_DATA_ATTR struct {
    uint8_t phase;
    uint8_t off_retries;
    time_t wake_at; /* quando o timer deveria acordar (0 = desconhecido) */
} s_rtc;

/* Dorme `seconds`. O botão BOOT (GPIO0, nível baixo) também acorda; se ele
 * não ficar apertado até o fim do tempo (portal_boot_held), a placa dorme o
 * que faltava. A placa tem pull-up externo no BOOT; o interno garante. */
static void sleep_for(uint32_t seconds)
{
    wifi_sta_stop();
    time_t now = time(NULL);
    s_rtc.wake_at = schedule_time_is_valid(now) ? now + (time_t) seconds : 0;
    ESP_LOGI(TAG, "deep sleep por %u s", (unsigned) seconds);
    rtc_gpio_pullup_en(GPIO_NUM_0);
    rtc_gpio_pulldown_dis(GPIO_NUM_0);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
    esp_sleep_enable_timer_wakeup((uint64_t) seconds * 1000000ULL);
    esp_deep_sleep_start();
}

/* Botão apertado por menos que o necessário: volta a dormir até a hora que
 * já estava marcada (o timer se perde quando o botão acorda a placa). */
static uint32_t remaining_sleep_s(void)
{
    time_t now = time(NULL);
    if (s_rtc.wake_at != 0 && schedule_time_is_valid(now) && s_rtc.wake_at > now) {
        return (uint32_t) (s_rtc.wake_at - now);
    }
    return 1;
}

static uint32_t next_normal_sleep(void)
{
    time_t now = time(NULL);
    if (!schedule_time_is_valid(now)) return config_get()->interval_s;
    return schedule_next_sleep_s(now, config_get()->interval_s,
                                 config_get()->quiet_start_h, config_get()->quiet_end_h);
}

static bool in_quiet_now(void)
{
    time_t now = time(NULL);
    return schedule_time_is_valid(now) &&
           schedule_in_quiet(now, config_get()->quiet_start_h, config_get()->quiet_end_h);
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
        sleep_for(config_get()->recheck_s);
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
    config_load();

    /* BOOT apertado durante o deep sleep: só vale se seguir apertado por 5 s. */
    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) {
        if (!portal_boot_held()) {
            ESP_LOGI(TAG, "BOOT solto antes da hora: volta a dormir");
            sleep_for(remaining_sleep_s());
        }
        door_detector_init();
        portal_run();
        esp_restart();
    }

    bool from_sleep = esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
    esp_reset_reason_t reset = esp_reset_reason();
    bool manual_start = !from_sleep && (reset == ESP_RST_POWERON || reset == ESP_RST_EXT || reset == ESP_RST_SW);

    door_detector_init();

    /* Janela sem verificação: nem liga o Wi-Fi (só em retomada normal). */
    if (s_rtc.phase == PHASE_NORMAL && in_quiet_now()) {
        sleep_for(schedule_seconds_until_hour(time(NULL), config_get()->quiet_end_h));
    }

    if (!wifi_sta_connect()) {
        sleep_for(s_rtc.phase == PHASE_RECHECK ? 60 : config_get()->interval_s);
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
        sleep_for(schedule_seconds_until_hour(time(NULL), config_get()->quiet_end_h));
    }

    if (s_rtc.phase == PHASE_RECHECK) {
        cycle_recheck();
    } else {
        cycle_normal();
    }
}
