#include "config.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "config";

/* ECHOFI_WIFI_SSID_ENV/ECHOFI_WIFI_PASSWORD_ENV vêm do ambiente (ver
 * main/CMakeLists.txt). Sem elas, usa o Kconfig. */
#if defined(ECHOFI_WIFI_SSID_ENV) && defined(ECHOFI_WIFI_PASSWORD_ENV)
#define DEFAULT_SSID ECHOFI_WIFI_SSID_ENV
#define DEFAULT_PASS ECHOFI_WIFI_PASSWORD_ENV
#else
#define DEFAULT_SSID CONFIG_ECHOFI_WIFI_SSID
#define DEFAULT_PASS CONFIG_ECHOFI_WIFI_PASSWORD
#endif

#define NVS_NS  "echofi"
#define NVS_KEY "cfg"
#define CFG_VERSION 1

typedef struct {
    uint8_t version;
    echofi_config_t cfg;
} stored_t;

static echofi_config_t s_cfg;

static void set_defaults(echofi_config_t *c)
{
    memset(c, 0, sizeof *c);
    strlcpy(c->ssid, DEFAULT_SSID, sizeof c->ssid);
    strlcpy(c->pass, DEFAULT_PASS, sizeof c->pass);
    strlcpy(c->air_ip, CONFIG_ECHOFI_AIR_IP, sizeof c->air_ip);
    c->interval_s = CONFIG_ECHOFI_CHECK_INTERVAL_S;
    c->recheck_s = CONFIG_ECHOFI_RECHECK_DELAY_S;
    c->quiet_start_h = CONFIG_ECHOFI_QUIET_START_H;
    c->quiet_end_h = CONFIG_ECHOFI_QUIET_END_H;
#ifdef CONFIG_ECHOFI_SPEAKER_VOLUME_PCT
    c->volume_pct = CONFIG_ECHOFI_SPEAKER_VOLUME_PCT;
#else
    c->volume_pct = 50;
#endif
}

esp_err_t config_load(void)
{
    set_defaults(&s_cfg);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_OK;
    stored_t st;
    size_t len = sizeof st;
    esp_err_t err = nvs_get_blob(h, NVS_KEY, &st, &len);
    nvs_close(h);
    if (err == ESP_OK && len == sizeof st && st.version == CFG_VERSION) {
        const char *why;
        if (config_validate(&st.cfg, &why)) {
            s_cfg = st.cfg;
            ESP_LOGI(TAG, "configuração da NVS: rede \"%s\", ar %s, ciclo %u s", s_cfg.ssid,
                     s_cfg.air_ip, (unsigned) s_cfg.interval_s);
        } else {
            ESP_LOGW(TAG, "configuração da NVS inválida (%s): usando padrões", why);
        }
    }
    return ESP_OK;
}

esp_err_t config_save(const echofi_config_t *c)
{
    if (!config_validate(c, NULL)) return ESP_ERR_INVALID_ARG;
    stored_t st = {.version = CFG_VERSION, .cfg = *c};
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, NVS_KEY, &st, sizeof st);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) s_cfg = *c;
    return err;
}

const echofi_config_t *config_get(void) { return &s_cfg; }
