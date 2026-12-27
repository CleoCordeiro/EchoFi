/* Página /echofi e API JSON. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "../../littlefs/our_lfs.h"
#include "echofi_web.h" /* gerado pelo build.sh a partir de web/index.html */

/* ---- página /echofi e API JSON ---- */
static int json_reply(http_request_t *r, int code, const char *body)
{
    r->responseCode = code;
    http_setup(r, httpMimeTypeJson);
    poststr(r, body);
    poststr(r, NULL);
    return 0;
}

static int send_page(http_request_t *r)
{
    http_setup(r, httpMimeTypeHTML);
    for (size_t off = 0; off < echofi_web_len; off += 512) {
        size_t n = echofi_web_len - off < 512 ? echofi_web_len - off : 512;
        postany(r, echofi_web + off, (int) n);
    }
    poststr(r, NULL);
    return 0;
}

#define STATE_MAX 1536
static int api_state(http_request_t *r)
{
    char *j = malloc(STATE_MAX);
    if (!j) return json_reply(r, 500, "{}");
    char cfgj[200], ssid[200];
    echofi_settings_t set = ef_settings_get();
    echofi_settings_to_json(&set, cfgj, sizeof cfgj);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    ef_heap_note();
    const echofi_door_t *door = ef_door();
    const ef_checks_t *checks = ef_checks();
    int n = snprintf(j, STATE_MAX,
             "{\"door\":\"%s\",\"door_s\":%u,\"battery_mv\":%d,\"battery_pct\":%d,\"last\":\"%s\",\"err\":\"%s\",\"heap\":%u,\"heap_min\":%u,"
             "\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s},\"cfg\":%s,"
             "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},"
             "\"cloud\":{\"id\":\"%s\",\"owner\":\"%s\",\"err\":\"%s\"},"
             "\"wakes\":%u,\"last_awake_s\":%u,\"reason\":%d,"
             "\"checks\":{\"n\":%u,\"total_ms\":%u,\"max_ms\":%u,\"last_ms\":%u,\"off\":%u,\"fail\":%u}}",
             door->open < 0 ? "unknown" : (door->open ? "open" : "closed"), (unsigned) door->door_s,
             ef_battery_mv(), echofi_battery_pct(ef_battery_mv()), ef_air_last(), ef_air_error(), (unsigned) xPortGetFreeHeapSize(), (unsigned) ef_heap_min(),
             ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(),
             Main_HasWiFiConnected() ? "true" : "false", cfgj,
             ef_cert_present() ? "true" : "false",
             ef_key_present() ? "true" : "false",
             ef_air_test_state(), ef_air_test_text(),
             ef_cloud_uid(), ef_cloud_owner(), ef_cloud_error(),
             (unsigned) ef_diag()->wakes, (unsigned) ef_diag()->awake_s, (int) g_rebootReason,
             (unsigned) checks->n, (unsigned) checks->total_ms, (unsigned) checks->max_ms,
             (unsigned) checks->last_ms, (unsigned) checks->off, (unsigned) checks->fail);
    if (n < 0 || n >= STATE_MAX) json_reply(r, 500, "{}"); /* JSON cortado não serve */
    else json_reply(r, 200, j);
    free(j);
    return 0;
}

static int api_scan(http_request_t *r)
{
    char *j = malloc(1536);
    if (!j || ef_scan_json("{", j, 1536) < 0) { free(j); return json_reply(r, 500, "{}"); }
    json_reply(r, 200, j);
    free(j);
    return 0;
}

#define BODY_TIMEOUT_S 15

/* Corpo inteiro do pedido em buf (termina em 0). Devolve o tamanho, -413 se não cabe ou -400 se
 * faltou parte: o servidor só entrega o primeiro pacote. */
static int read_body(http_request_t *r, char *buf, int max)
{
    int total = r->contentLength >= 0 ? r->contentLength : r->bodylen;
    if (total > max - 1) return -413;
    int n = r->bodylen < total ? r->bodylen : total;
    if (n < 0) return -400;
    memcpy(buf, r->bodystart, n);
    struct timeval tv = {BODY_TIMEOUT_S, 0};
    setsockopt(r->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    while (n < total) {
        int k = recv(r->fd, buf + n, total - n, 0);
        if (k <= 0) return -400;
        n += k;
    }
    buf[n] = 0;
    return n;
}

/* /api/lfs/: no lugar da rota do OpenBeken (remendo em rest_interface.c), que entregava e
 * sobrescrevia qualquer arquivo sem senha. */
int EchoFi_FileRequest(http_request_t *r, int write)
{
    const char *path = r->url + strlen("api/lfs/");
    if (!echofi_storage_web_allowed(path, write)) return json_reply(r, write ? 403 : 404, "{}");
    char name[32];
    snprintf(name, sizeof name, "%.*s", (int) strcspn(path, "?"), path);
    if (!write) {
        byte *b = LFS_ReadFile(name);
        if (!b) return json_reply(r, 404, "{}");
        json_reply(r, 200, (const char *) b);
        free(b);
        return 0;
    }
    char *body = malloc(ECHOFI_UPLOAD_MAX + 1);
    if (!body) return json_reply(r, 500, "{}");
    int n = read_body(r, body, ECHOFI_UPLOAD_MAX + 1), code = 200;
    if (n <= 0) code = n == -413 ? 413 : 400;
    else {
        init_lfs(1);
        if (lfs_present()) lfs_mkdir(&lfs, "echofi"); /* já existir não é erro */
        if (echofi_storage_write(name, body, n) != 0) code = 500;
    }
    memset(body, 0, ECHOFI_UPLOAD_MAX + 1); /* pode ser a chave */
    free(body);
    return json_reply(r, code, code == 500 ? "{\"err\":\"sem espaço na memória do sensor\"}" : "{}");
}

int echofi_http(http_request_t *r)
{
    const char *u = r->url; /* "echofi", "echofi/api/state", ... */
    ef_touch(); /* página em uso: não dorme */
    if (!strncmp(u, "echofi/api/state", 16)) return api_state(r);
    if (!strncmp(u, "echofi/api/air/scan", 19)) return api_scan(r);
    if (r->method == HTTP_POST) {
        if (!strncmp(u, "echofi/api/config", 17)) {
            char body[512];
            int n = read_body(r, body, sizeof body);
            if (n <= 0) return json_reply(r, n == -413 ? 413 : 400, "{}");
            char owner[ECHOFI_UID_MAX];
            int has = echofi_owner_from_json(body, owner);
            int saved = has < 0 ? EF_SETTINGS_EINVAL : ef_settings_update(ef_edit_json, body);
            if (saved == EF_SETTINGS_EINVAL) return json_reply(r, 400, "{\"err\":\"ajuste inválido\"}");
            if (saved != EF_SETTINGS_OK || (has && ef_cloud_owner_set(owner) != 0))
                return json_reply(r, 500, "{\"err\":\"sem espaço na memória do sensor\"}");
            ef_led_confirm();
            return json_reply(r, 200, "{}");
        }
        if (!strncmp(u, "echofi/api/air/test", 19)) {
            echofi_settings_t set = ef_settings_get();
            if (!set.ip[0] && !set.di[0]) return json_reply(r, 400, "{}");
            return json_reply(r, ef_air_start_read(set.ip, set.port, set.di) == 0 ? 200 : 409, "{}");
        }
        if (!strncmp(u, "echofi/api/save", 15)) {
            json_reply(r, 200, "{}");
            CMD_ExecuteCommand("reboot", 0);
            return 0;
        }
    }
    if (r->method == HTTP_GET && (u[6] == 0 || u[6] == '?' || u[6] == '/')) return send_page(r);
    return json_reply(r, 404, "{}");
}

#endif
