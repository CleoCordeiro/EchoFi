#include "setup_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "door_camera.h"
#include "air_control.h"
#include "door_detector.h"
#include "training_capture.h"

static const char *TAG = "setup";

static const char PAGE[] =
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>EchoFi</title><body style='font-family:sans-serif;max-width:480px;margin:1em auto'>"
    "<h3>EchoFi: configurar a porta</h3>"
    "<img id=i src=/snap.jpg style='width:100%'>"
    "<p><button onclick=\"i.src='/snap.jpg?'+Date.now()\">Nova foto</button> "
    "<a href=/status>status</a> <a href=/air/scan>ares na rede</a></p>"
    "<form action=/roi>Região da porta (% da imagem):<br>"
    "x <input name=x size=3 value=0> y <input name=y size=3 value=0> "
    "w <input name=w size=3 value=100> h <input name=h size=3 value=100> "
    "<button>Salvar</button></form>"
    "<p>O retângulo branco na foto mostra a região atual.</p>";

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t pgm_handler(httpd_req_t *req)
{
    camera_fb_t *fb = door_camera_grab(CONFIG_ECHOFI_CAM_WARMUP_FRAMES);
    if (!fb) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sem foto");
    char head[32];
    int n = snprintf(head, sizeof head, "P5\n%d %d\n255\n", (int) fb->width, (int) fb->height);
    httpd_resp_set_type(req, "image/x-portable-graymap");
    httpd_resp_send_chunk(req, head, n);
    esp_err_t err = httpd_resp_send_chunk(req, (const char *) fb->buf, fb->len);
    httpd_resp_send_chunk(req, NULL, 0);
    esp_camera_fb_return(fb);
    return err;
}

static void draw_roi(camera_fb_t *fb, door_roi_t r)
{
    int x0 = r.x * fb->width / 100, y0 = r.y * fb->height / 100;
    int x1 = (r.x + r.w) * fb->width / 100 - 1, y1 = (r.y + r.h) * fb->height / 100 - 1;
    if (x1 >= (int) fb->width) x1 = fb->width - 1;
    if (y1 >= (int) fb->height) y1 = fb->height - 1;
    for (int x = x0; x <= x1; x++) { fb->buf[y0 * fb->width + x] = 255; fb->buf[y1 * fb->width + x] = 255; }
    for (int y = y0; y <= y1; y++) { fb->buf[y * fb->width + x0] = 255; fb->buf[y * fb->width + x1] = 255; }
}

static esp_err_t jpg_handler(httpd_req_t *req)
{
    camera_fb_t *fb = door_camera_grab(CONFIG_ECHOFI_CAM_WARMUP_FRAMES);
    if (!fb) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sem foto");
    draw_roi(fb, door_detector_get_roi());
    uint8_t *jpg = NULL;
    size_t len = 0;
    bool ok = frame2jpg(fb, 80, &jpg, &len);
    esp_camera_fb_return(fb);
    if (!ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "jpeg");
    httpd_resp_set_type(req, "image/jpeg");
    esp_err_t err = httpd_resp_send(req, (const char *) jpg, len);
    free(jpg);
    return err;
}

static int query_int(const char *q, const char *key, int def)
{
    char v[8];
    if (httpd_query_key_value(q, key, v, sizeof v) == ESP_OK) return atoi(v);
    return def;
}

static esp_err_t roi_handler(httpd_req_t *req)
{
    char q[64] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    door_roi_t cur = door_detector_get_roi();
    door_roi_t r = {
        query_int(q, "x", cur.x), query_int(q, "y", cur.y),
        query_int(q, "w", cur.w), query_int(q, "h", cur.h),
    };
    if (door_detector_set_roi(r) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ROI inválida (w,h >= 20 e dentro da imagem)");
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    door_result_t res;
    door_detector_observe(&res);
    door_roi_t r = door_detector_get_roi();
    char buf[256];
    snprintf(buf, sizeof buf,
             "{\"roi\":{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d},\"brightness\":%d,"
             "\"model\":%s,\"p_open\":%.3f,\"state\":\"%s\",\"why\":\"%s\"}",
             r.x, r.y, r.w, r.h, res.brightness,
             door_detector_has_model() ? "true" : "false", res.p_open,
             door_state_name(res.state), res.why);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

/* GET /air/scan: lista os aparelhos OCF da rede (di, ip, porta, mac) e qual
 * está escolhido. A página de configuração usa isto para o Cléo escolher. */
static esp_err_t air_scan_handler(httpd_req_t *req)
{
    air_found_t f[8];
    int n = air_scan(f, 8, 0);
    char sel[37];
    bool has = air_get_selected(sel);
    char *buf = malloc(2048);
    if (!buf) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "memória");
    int o = snprintf(buf, 2048, "{\"selected\":\"%s\",\"found\":[", has ? sel : "");
    for (int i = 0; i < n && o < 1800; i++) {
        o += snprintf(buf + o, 2048 - o,
                      "%s{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"mac_ok\":%s}",
                      i ? "," : "", f[i].di, f[i].ip, f[i].port, f[i].mac[0], f[i].mac[1], f[i].mac[2],
                      f[i].mac[3], f[i].mac[4], f[i].mac[5], f[i].mac_ok ? "true" : "false");
    }
    snprintf(buf + o, 2048 - o, "]}");
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    free(buf);
    return err;
}

/* GET /air/select?di=<uuid>: grava o ar escolhido na NVS. */
static esp_err_t air_select_handler(httpd_req_t *req)
{
    char q[96] = "", di[40] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    if (httpd_query_key_value(q, "di", di, sizeof di) != ESP_OK || !air_select(di)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "di inválido (36 caracteres)");
    }
    ESP_LOGI(TAG, "ar escolhido: %s", di);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

/* GET /train/shot?label=open|closed[&count=1..5]: tira foto(s) e grava no
 * cartão SD (modo de treino). Responde com os contadores. */
static esp_err_t train_shot_handler(httpd_req_t *req)
{
    char q[48] = "", label[8] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    if (httpd_query_key_value(q, "label", label, sizeof label) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "use ?label=open ou closed");
    }
    int count = query_int(q, "count", 1);
    if (count < 1) count = 1;
    if (count > 5) count = 5;

    esp_err_t err = ESP_OK;
    for (int i = 0; i < count && err == ESP_OK; i++) {
        err = training_shot(label);
        if (err == ESP_OK && i + 1 < count) vTaskDelay(pdMS_TO_TICKS(500));
    }
    training_status_t st;
    training_status(&st);
    char buf[200];
    snprintf(buf, sizeof buf, "{\"ok\":%s,\"sd_ok\":%s,\"open\":%d,\"closed\":%d,\"last\":\"%s\"}",
             err == ESP_OK ? "true" : "false", st.sd_ok ? "true" : "false", st.n_open, st.n_closed, st.last);
    httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) httpd_resp_set_status(req, "500 Internal Server Error");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

/* GET /train/status: contadores e se o cartão está montado. */
static esp_err_t train_status_handler(httpd_req_t *req)
{
    training_status_t st;
    training_status(&st);
    char buf[200];
    snprintf(buf, sizeof buf, "{\"sd_ok\":%s,\"open\":%d,\"closed\":%d,\"last\":\"%s\"}",
             st.sd_ok ? "true" : "false", st.n_open, st.n_closed, st.last);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

esp_err_t setup_server_run(int seconds)
{
    esp_err_t err = door_camera_init();
    if (err != ESP_OK) return err;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    httpd_handle_t srv;
    err = httpd_start(&srv, &cfg);
    if (err != ESP_OK) {
        door_camera_shutdown();
        return err;
    }
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
        {.uri = "/snap.jpg", .method = HTTP_GET, .handler = jpg_handler},
        {.uri = "/snap.pgm", .method = HTTP_GET, .handler = pgm_handler},
        {.uri = "/roi", .method = HTTP_GET, .handler = roi_handler},
        {.uri = "/status", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/train/shot", .method = HTTP_GET, .handler = train_shot_handler},
        {.uri = "/train/status", .method = HTTP_GET, .handler = train_status_handler},
        {.uri = "/air/scan", .method = HTTP_GET, .handler = air_scan_handler},
        {.uri = "/air/select", .method = HTTP_GET, .handler = air_select_handler},
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(srv, &uris[i]);

    ESP_LOGI(TAG, "Modo de configuração por %d s. Abra no navegador (mesma rede)", seconds);
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));

    httpd_stop(srv);
    training_close();
    door_camera_shutdown();
    return ESP_OK;
}
