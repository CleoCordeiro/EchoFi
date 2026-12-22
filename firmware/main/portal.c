#include "portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_idf_version.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "air_control.h"
#include "alert_audio.h"
#include "config.h"
#include "door_camera.h"
#include "door_detector.h"
#include "setup_server.h"
#include "status_led.h"

static const char *TAG = "portal";

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");

/* Estado do Wi-Fi de casa (STA) enquanto o portal está no ar. */
enum { CONN_IDLE = 0, CONN_PENDING = 1, CONN_OK = 2, CONN_FAIL = 3 };
static volatile int s_conn = CONN_IDLE;
static volatile bool s_sta_ip;
static volatile uint8_t s_last_reason;
static char s_sta_ip_str[16];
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

/* ---------- utilidades JSON ---------- */

/* Copia `s` escapado para dentro de aspas JSON; troca bytes de controle. */
static int json_str(char *out, size_t n, const char *s)
{
    size_t o = 0;
    if (n < 3) return 0;
    out[o++] = '"';
    for (; *s && o + 7 < n; s++) {
        unsigned char c = (unsigned char) *s;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = c; }
        else if (c < 0x20) { out[o++] = ' '; }
        else out[o++] = c;
    }
    out[o++] = '"';
    out[o] = 0;
    return (int) o;
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static int remaining_s(void)
{
    int left = CONFIG_ECHOFI_PORTAL_IDLE_S - (int) (setup_server_idle_us() / 1000000);
    return left < 0 ? 0 : left;
}

/* Lê o corpo (urlencoded) para `buf`. false se vazio, grande demais ou erro. */
static bool read_body(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len == 0 || req->content_len >= cap) return false;
    size_t got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r <= 0) return false;
        got += r;
    }
    buf[got] = 0;
    return true;
}

/* ---------- rotas ---------- */

static esp_err_t index_handler(httpd_req_t *req)
{
    setup_server_touch();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *) index_html_start, index_html_end - index_html_start);
}

static esp_err_t ping_handler(httpd_req_t *req)
{
    setup_server_touch();
    char b[40];
    snprintf(b, sizeof b, "{\"remaining_s\":%d}", remaining_s());
    return send_json(req, b);
}

static esp_err_t state_handler(httpd_req_t *req)
{
    setup_server_touch();
    const echofi_config_t *c = config_get();
    door_roi_t roi = door_detector_get_roi();
    char di[37] = "";
    air_get_selected(di);

    wifi_ap_record_t ap;
    bool up = s_sta_ip && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;

    char ssid[120], sta_ssid[120] = "\"\"";
    json_str(ssid, sizeof ssid, c->ssid);
    if (up) json_str(sta_ssid, sizeof sta_ssid, (const char *) ap.ssid);

    char b[700];
    snprintf(b, sizeof b,
             "{\"ssid\":%s,\"has_pass\":%s,\"interval_min\":%u,\"recheck_min\":%u,"
             "\"quiet_start\":%u,\"quiet_end\":%u,\"volume\":%u,"
             "\"roi\":{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d},\"air\":\"%s\",\"remaining_s\":%d,"
             "\"sta\":{\"ok\":%s,\"ssid\":%s,\"ip\":\"%s\",\"rssi\":%d}}",
             ssid, c->pass[0] ? "true" : "false", (unsigned) (c->interval_s / 60),
             (unsigned) (c->recheck_s / 60), c->quiet_start_h, c->quiet_end_h, c->volume_pct,
             roi.x, roi.y, roi.w, roi.h, di, remaining_s(), up ? "true" : "false", sta_ssid,
             up ? s_sta_ip_str : "", up ? ap.rssi : 0);
    return send_json(req, b);
}

static const char *auth_name(wifi_auth_mode_t m)
{
    switch (m) {
    case WIFI_AUTH_OPEN: return "Aberta";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    default: return "WPA2";
    }
}

static esp_err_t wifi_scan_handler(httpd_req_t *req)
{
    setup_server_touch();
    wifi_scan_config_t sc = {.show_hidden = false, .scan_type = WIFI_SCAN_TYPE_ACTIVE,
                             .scan_time.active = {.min = 80, .max = 160}};
    /* A busca falha (ESP_ERR_WIFI_STATE) enquanto o STA tenta conectar: para a tentativa. */
    if (!s_sta_ip && s_conn != CONN_PENDING) esp_wifi_disconnect();
    esp_err_t serr = esp_wifi_scan_start(&sc, true);
    if (serr != ESP_OK) {
        ESP_LOGW(TAG, "busca de redes falhou: %s", esp_err_to_name(serr));
        return send_json(req, "{\"nets\":[],\"error\":true}");
    }
    uint16_t n = 24;
    wifi_ap_record_t *recs = calloc(n, sizeof *recs);
    if (!recs) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "memória");
    esp_wifi_scan_get_ap_records(&n, recs);

    /* mesmo SSID em vários roteadores: fica o de sinal mais forte */
    for (int i = 0; i < n; i++) {
        if (!recs[i].ssid[0]) { recs[i].rssi = -127; continue; }
        for (int k = 0; k < i; k++) {
            if (recs[k].rssi != -127 && strcmp((char *) recs[k].ssid, (char *) recs[i].ssid) == 0) {
                if (recs[i].rssi > recs[k].rssi) recs[k].rssi = -127; else recs[i].rssi = -127;
            }
        }
    }
    size_t cap = 4096;
    char *b = malloc(cap);
    if (!b) { free(recs); return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "memória"); }
    size_t o = snprintf(b, cap, "{\"nets\":[");
    bool first = true;
    for (int round = 0; round < n; round++) { /* ordena por sinal sem alocar */
        int best = -1;
        for (int i = 0; i < n; i++) {
            if (recs[i].rssi != -127 && (best < 0 || recs[i].rssi > recs[best].rssi)) best = i;
        }
        if (best < 0 || o + 220 > cap) break;
        char s[100];
        json_str(s, sizeof s, (const char *) recs[best].ssid);
        o += snprintf(b + o, cap - o, "%s{\"ssid\":%s,\"rssi\":%d,\"ch\":%d,\"open\":%s,\"sec\":\"%s\"}",
                      first ? "" : ",", s, recs[best].rssi, recs[best].primary,
                      recs[best].authmode == WIFI_AUTH_OPEN ? "true" : "false", auth_name(recs[best].authmode));
        first = false;
        recs[best].rssi = -127;
    }
    snprintf(b + o, cap - o, "]}");
    esp_err_t err = send_json(req, b);
    free(b);
    free(recs);
    return err;
}

static esp_err_t wifi_connect_handler(httpd_req_t *req)
{
    setup_server_touch();
    char body[256];
    if (!read_body(req, body, sizeof body)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "corpo");
    char ssid[33], pass[65];
    if (config_form_get(body, "ssid", ssid, sizeof ssid) <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid");
    }
    if (config_form_get(body, "pass", pass, sizeof pass) < 0) pass[0] = 0;
    /* senha em branco na rede já salva = usa a salva */
    if (!pass[0] && strcmp(ssid, config_get()->ssid) == 0) strlcpy(pass, config_get()->pass, sizeof pass);

    wifi_config_t sta = {0};
    strlcpy((char *) sta.sta.ssid, ssid, sizeof sta.sta.ssid);
    strlcpy((char *) sta.sta.password, pass, sizeof sta.sta.password);
    sta.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;

    s_conn = CONN_PENDING;
    s_sta_ip = false;
    s_last_reason = 0;
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    esp_wifi_connect();
    return send_json(req, "{\"started\":true}");
}

static const char *reason_text(uint8_t r)
{
    switch (r) {
    case WIFI_REASON_NO_AP_FOUND: return "Rede não encontrada (muito longe ou fora de 2,4 GHz).";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
    case WIFI_REASON_AUTH_EXPIRE: return "Senha incorreta.";
    case 0: return "Tempo esgotado.";
    default: return "A rede recusou a conexão.";
    }
}

static esp_err_t wifi_status_handler(httpd_req_t *req)
{
    setup_server_touch();
    char b[200];
    if (s_conn == CONN_OK || (s_conn == CONN_PENDING && s_sta_ip)) {
        wifi_ap_record_t ap;
        int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
        s_conn = CONN_OK;
        snprintf(b, sizeof b, "{\"state\":2,\"ip\":\"%s\",\"rssi\":%d}", s_sta_ip_str, rssi);
    } else if (s_conn == CONN_FAIL) {
        snprintf(b, sizeof b, "{\"state\":3,\"why\":\"%s\"}", reason_text(s_last_reason));
    } else {
        snprintf(b, sizeof b, "{\"state\":%d}", s_conn);
    }
    return send_json(req, b);
}

static esp_err_t beep_handler(httpd_req_t *req)
{
    setup_server_touch();
    char body[48] = "", v[8] = "";
    read_body(req, body, sizeof body);
    int vol = config_form_get(body, "vol", v, sizeof v) > 0 ? atoi(v) : config_get()->volume_pct;
    alert_audio_beeps(2, vol);
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t save_handler(httpd_req_t *req)
{
    setup_server_touch();
    char body[1024];
    if (!read_body(req, body, sizeof body)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "formulário");

    echofi_config_t c = *config_get();
    const char *why = NULL;
    if (!config_apply_form(&c, body, &why)) {
        char b[160];
        snprintf(b, sizeof b, "{\"ok\":false,\"why\":\"%s\"}", why);
        return send_json(req, b);
    }
    /* área da porta (x,y,w,h em %) */
    char v[8];
    door_roi_t cur = door_detector_get_roi(), roi = cur;
    if (config_form_get(body, "x", v, sizeof v) > 0) roi.x = atoi(v);
    if (config_form_get(body, "y", v, sizeof v) > 0) roi.y = atoi(v);
    if (config_form_get(body, "w", v, sizeof v) > 0) roi.w = atoi(v);
    if (config_form_get(body, "h", v, sizeof v) > 0) roi.h = atoi(v);
    if (memcmp(&roi, &cur, sizeof roi) != 0 && door_detector_set_roi(roi) != ESP_OK) {
        return send_json(req, "{\"ok\":false,\"why\":\"área da porta inválida\"}");
    }
    if (config_save(&c) != ESP_OK) {
        return send_json(req, "{\"ok\":false,\"why\":\"não consegui gravar na memória da placa\"}");
    }
    send_json(req, "{\"ok\":true}");
    s_saved = true;
    return ESP_OK;
}

/* ---------- portal cativo: DNS que responde 192.168.4.1 para tudo ---------- */

#define PORTAL_IP_STR "192.168.4.1"
static volatile bool s_dns_run;
static volatile bool s_dns_done = true;

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock >= 0) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY)};
        struct timeval tv = {.tv_sec = 0, .tv_usec = 400000};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        if (bind(sock, (struct sockaddr *) &a, sizeof a) == 0) {
            uint8_t q[256 + 16];
            struct in_addr ip;
            inet_aton(PORTAL_IP_STR, &ip);
            while (s_dns_run) {
                struct sockaddr_in from;
                socklen_t fl = sizeof from;
                int n = recvfrom(sock, q, 256, 0, (struct sockaddr *) &from, &fl);
                if (n < 17 || (q[2] & 0x80)) continue; /* curto demais ou já é resposta */
                int p = 12;
                while (p < n && q[p]) p += q[p] + 1; /* pula o nome */
                if (p + 5 > n) continue;
                int qend = p + 5; /* 0 final + tipo(2) + classe(2) */
                static int logged;
                if (logged < 25) {
                    char name[64];
                    int o2 = 0;
                    for (int i = 12; i < p && o2 < 60; i += q[i] + 1) {
                        for (int k = 1; k <= q[i] && o2 < 60; k++) name[o2++] = (char) q[i + k];
                        if (i + q[i] + 1 < p) name[o2++] = '.';
                    }
                    name[o2] = 0;
                    ESP_LOGI(TAG, "DNS %s tipo %d de %s", name, (q[p + 1] << 8) | q[p + 2], inet_ntoa(from.sin_addr));
                    logged++;
                }
                int qtype = (q[p + 1] << 8) | q[p + 2];
                q[2] = 0x81; q[3] = 0x80; /* resposta, recursão disponível */
                q[6] = 0; q[7] = (qtype == 1) ? 1 : 0; /* só responde A; AAAA etc. ficam vazios */
                q[8] = q[9] = q[10] = q[11] = 0;
                int o = qend;
                if (qtype == 1) {
                    static const uint8_t rr[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4};
                    memcpy(q + o, rr, sizeof rr);
                    o += sizeof rr;
                    memcpy(q + o, &ip.s_addr, 4);
                    o += 4;
                }
                sendto(sock, q, o, 0, (struct sockaddr *) &from, fl);
            }
        } else {
            ESP_LOGW(TAG, "DNS do portal: bind falhou");
        }
        close(sock);
    }
    s_dns_done = true;
    vTaskDelete(NULL);
}

/* Qualquer endereço desconhecido (os testes de internet do Android/iOS/Windows
 * caem aqui) manda para a página: o celular mostra "Entrar na rede". */
static esp_err_t redirect_404(httpd_req_t *req, httpd_err_code_t err)
{
    static int logged;
    if (logged++ < 25) ESP_LOGI(TAG, "portal cativo: %s redirecionado", req->uri);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" PORTAL_IP_STR "/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, "", 0);
}

/* ---------- Wi-Fi: AP + STA ---------- */

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = data;
        s_sta_ip = false;
        s_last_reason = e->reason;
        if (s_conn == CONN_PENDING) s_conn = CONN_FAIL;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(s_sta_ip_str, sizeof s_sta_ip_str, IPSTR, IP2STR(&e->ip_info.ip));
        s_sta_ip = true;
        if (s_conn == CONN_PENDING) s_conn = CONN_OK;
    }
}

static void wifi_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap(); /* 192.168.4.1 */
    {
        /* O DHCP entrega a própria placa como DNS (e, onde há suporte, o
         * endereço do portal cativo, opção 114): o celular abre a página. */
        esp_netif_dns_info_t dns = {0};
        dns.ip.type = ESP_IPADDR_TYPE_V4;
        inet_aton(PORTAL_IP_STR, &dns.ip.u_addr.ip4);
        esp_netif_set_dns_info(ap_netif, ESP_NETIF_DNS_MAIN, &dns);
        uint8_t offer = 0x02; /* OFFER_DNS */
        esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof offer);
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 4, 0)
        static const char uri[] = "http://" PORTAL_IP_STR "/";
        esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, (void *) uri, sizeof uri - 1);
#endif
    }
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, NULL));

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
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));

    /* Já tenta o Wi-Fi salvo, para a busca de ares funcionar sem digitar nada. */
    const echofi_config_t *c = config_get();
    wifi_config_t sta = {0};
    strlcpy((char *) sta.sta.ssid, c->ssid, sizeof sta.sta.ssid);
    strlcpy((char *) sta.sta.password, c->pass, sizeof sta.sta.password);
    sta.sta.threshold.authmode = c->pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_connect();
}

void portal_run(void)
{
    ESP_LOGW(TAG, "Modo de configuração: conecte na rede \"%s\" e abra http://192.168.4.1/", CONFIG_ECHOFI_AP_SSID);
    s_saved = false;
    status_led_blink_start();
    wifi_start();

    bool cam = door_camera_init() == ESP_OK;
    if (!cam) ESP_LOGE(TAG, "câmera não iniciou; a página abre sem a foto");

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 20;
    cfg.lru_purge_enable = true;
    httpd_handle_t srv;
    if (httpd_start(&srv, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "servidor não subiu");
        status_led_blink_stop();
        return;
    }
    httpd_register_err_handler(srv, HTTPD_404_NOT_FOUND, redirect_404);
    s_dns_run = true;
    s_dns_done = false;
    xTaskCreate(dns_task, "portal_dns", 3072, NULL, 4, NULL);
    httpd_handle_t stream = cam ? setup_server_start_stream() : NULL;
    if (cam) setup_server_register(srv); /* /snap.jpg, /air/scan, /air/select, ... */
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
        {.uri = "/api/ping", .method = HTTP_GET, .handler = ping_handler},
        {.uri = "/api/state", .method = HTTP_GET, .handler = state_handler},
        {.uri = "/api/wifi/scan", .method = HTTP_GET, .handler = wifi_scan_handler},
        {.uri = "/api/wifi/connect", .method = HTTP_POST, .handler = wifi_connect_handler},
        {.uri = "/api/wifi/status", .method = HTTP_GET, .handler = wifi_status_handler},
        {.uri = "/api/beep", .method = HTTP_POST, .handler = beep_handler},
        {.uri = "/api/save", .method = HTTP_POST, .handler = save_handler},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(srv, &uris[i]);

    alert_audio_beeps(1, config_get()->volume_pct); /* avisa que entrou no modo */
    setup_server_touch();
    const int64_t idle_limit_us = (int64_t) CONFIG_ECHOFI_PORTAL_IDLE_S * 1000000;
    while (!s_saved && setup_server_idle_us() < idle_limit_us) vTaskDelay(pdMS_TO_TICKS(500));

    if (s_saved) vTaskDelay(pdMS_TO_TICKS(1500)); /* deixa a resposta sair */
    if (s_saved) ESP_LOGI(TAG, "ajustes salvos");
    else ESP_LOGI(TAG, "sem uso por %d s: saindo", CONFIG_ECHOFI_PORTAL_IDLE_S);
    s_dns_run = false;
    for (int i = 0; i < 20 && !s_dns_done; i++) vTaskDelay(pdMS_TO_TICKS(100));
    setup_server_stop_stream(stream);
    httpd_stop(srv);
    if (cam) door_camera_shutdown();
    esp_wifi_stop();
    status_led_blink_stop();
}
