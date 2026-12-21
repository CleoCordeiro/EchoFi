#include "portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "alert_audio.h"
#include "config.h"
#include "door_camera.h"
#include "door_detector.h"
#include "setup_server.h"

static const char *TAG = "portal";

static volatile bool s_saved;

bool portal_boot_held(void)
{
    /* Depois do deep sleep o pino ainda está sob controle do RTC. */
    rtc_gpio_deinit(GPIO_NUM_0);
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << GPIO_NUM_0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    const int step_ms = 50;
    for (int held = 0; held < CONFIG_ECHOFI_BOOT_HOLD_MS; held += step_ms) {
        if (gpio_get_level(GPIO_NUM_0) != 0) return false;
        vTaskDelay(pdMS_TO_TICKS(step_ms));
    }
    return true;
}

static const char STYLE[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>EchoFi</title><style>body{font-family:sans-serif;max-width:480px;margin:1em auto;padding:0 .5em}"
    "label{display:block;margin:.6em 0 .1em}input{width:100%;box-sizing:border-box;padding:.3em}"
    "input[type=checkbox]{width:auto}fieldset{margin:1em 0}button{padding:.5em 1em;margin:.3em 0}"
    ".e{color:#b00}img{width:100%;background:#222}</style><body><h2>EchoFi</h2>";

static esp_err_t send_page(httpd_req_t *req, const char *msg)
{
    const echofi_config_t *c = config_get();
    char ssid[200], air[64];
    config_html_escape(c->ssid, ssid, sizeof ssid);
    config_html_escape(c->air_ip, air, sizeof air);
    door_roi_t r = door_detector_get_roi();

    size_t cap = 6144;
    char *b = malloc(cap);
    if (!b) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "memória");
    int n = snprintf(b, cap, "%s", STYLE);
    if (msg) n += snprintf(b + n, cap - n, "<p class=e>%s</p>", msg);
    n += snprintf(b + n, cap - n,
        "<h3>Câmera</h3><img id=i src=/snap.jpg>"
        "<script>var i=document.getElementById('i');"
        "i.onload=i.onerror=function(){setTimeout(function(){i.src='/snap.jpg?'+Date.now()},1500)};</script>"
        "<p>Mire a câmera na porta. O retângulo branco é a região analisada.</p>"
        "<form action=/roi>x <input name=x value=%d style='width:3.5em'> y <input name=y value=%d style='width:3.5em'> "
        "w <input name=w value=%d style='width:3.5em'> h <input name=h value=%d style='width:3.5em'> "
        "<button>Salvar região (%%)</button></form>"
        "<form method=post action=/save>"
        "<fieldset><legend>Wi-Fi (2,4 GHz)</legend>"
        "<label>Rede (SSID)<input name=ssid maxlength=32 value=\"%s\"></label>"
        "<label>Senha (em branco mantém a atual)<input name=pass type=password maxlength=64 autocomplete=off></label>"
        "<label><input type=checkbox name=open value=1> Rede sem senha</label></fieldset>"
        "<fieldset><legend>Ar-condicionado</legend>"
        "<label>IP do ar<input name=air_ip maxlength=15 value=\"%s\"></label></fieldset>"
        "<fieldset><legend>Tempos</legend>"
        "<label>Verificar a cada (minutos, 1 a 120)<input name=interval_min type=number min=1 max=120 value=%u></label>"
        "<label>Esperar antes da 2ª foto (minutos, 1 a 30)<input name=recheck_min type=number min=1 max=30 value=%u></label>"
        "<label>Pausa: não verificar das (hora)<input name=quiet_start type=number min=0 max=23 value=%u></label>"
        "<label>até as (hora)<input name=quiet_end type=number min=0 max=23 value=%u></label></fieldset>"
        "<fieldset><legend>Aviso sonoro</legend>"
        "<label>Volume (1 a 100)<input name=volume type=number min=1 max=100 value=%u></label>"
        "<p><a href=/beep>Tocar aviso agora</a></p></fieldset>"
        "<button>Salvar e reiniciar</button></form>",
        r.x, r.y, r.w, r.h, ssid, air, (unsigned) (c->interval_s / 60), (unsigned) (c->recheck_s / 60),
        c->quiet_start_h, c->quiet_end_h, c->volume_pct);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    esp_err_t err = httpd_resp_send(req, b, n < (int) cap ? n : (int) cap - 1);
    free(b);
    return err;
}

static esp_err_t index_handler(httpd_req_t *req)
{
    setup_server_touch();
    return send_page(req, NULL);
}

static esp_err_t beep_handler(httpd_req_t *req)
{
    setup_server_touch();
    alert_audio_beeps(2, config_get()->volume_pct);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t save_handler(httpd_req_t *req)
{
    setup_server_touch();
    if (req->content_len == 0 || req->content_len >= 768) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "formulário inválido");
    }
    char body[768];
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = 0;

    echofi_config_t c = *config_get();
    const char *why = NULL;
    if (!config_apply_form(&c, body, &why)) return send_page(req, why);
    if (config_save(&c) != ESP_OK) return send_page(req, "não consegui gravar na memória da placa");

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
                            "<body style='font-family:sans-serif'><h3>Salvo.</h3>"
                            "<p>A placa vai reiniciar e entrar no ciclo normal. Pode fechar esta página.</p>");
    s_saved = true;
    return ESP_OK;
}

static void ap_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap(); /* 192.168.4.1 */
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    wifi_config_t ap = {
        .ap = {
            .ssid = CONFIG_ECHOFI_AP_SSID,
            .ssid_len = strlen(CONFIG_ECHOFI_AP_SSID),
            .channel = 6,
            .max_connection = 2,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    if (strlen(CONFIG_ECHOFI_AP_PASSWORD) >= 8) {
        strlcpy((char *) ap.ap.password, CONFIG_ECHOFI_AP_PASSWORD, sizeof ap.ap.password);
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void portal_run(void)
{
    ESP_LOGW(TAG, "Modo de configuração: conecte na rede \"%s\" e abra http://192.168.4.1/", CONFIG_ECHOFI_AP_SSID);
    s_saved = false;
    ap_start();

    bool cam = door_camera_init() == ESP_OK;
    if (!cam) ESP_LOGE(TAG, "câmera não iniciou; a página abre sem a foto");

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    httpd_handle_t srv;
    if (httpd_start(&srv, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "servidor não subiu");
        return;
    }
    if (cam) setup_server_register(srv);
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
        {.uri = "/save", .method = HTTP_POST, .handler = save_handler},
        {.uri = "/beep", .method = HTTP_GET, .handler = beep_handler},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(srv, &uris[i]);

    alert_audio_beeps(1, config_get()->volume_pct); /* avisa que entrou no modo */
    setup_server_touch();
    const int64_t idle_limit_us = (int64_t) CONFIG_ECHOFI_PORTAL_IDLE_S * 1000000;
    while (!s_saved && setup_server_idle_us() < idle_limit_us) vTaskDelay(pdMS_TO_TICKS(500));

    if (s_saved) vTaskDelay(pdMS_TO_TICKS(1500)); /* deixa a resposta sair */
    if (s_saved) ESP_LOGI(TAG, "ajustes salvos");
    else ESP_LOGI(TAG, "sem uso por %d s: saindo", CONFIG_ECHOFI_PORTAL_IDLE_S);
    httpd_stop(srv);
    if (cam) door_camera_shutdown();
    esp_wifi_stop();
}
