/* Driver EchoFi: página de configuração (/echofi), leitura do ar e comandos.
 *   EchoFiHeap                  heap livre agora
 *   EchoFiAirRead <ip> [porta]  handshake DTLS + GET /oic/d + GET /power/vs/0 (só leitura)
 *   EchoFiBle [start|stop|resetpass]  Bluetooth LE de configuração (docs/ble-gatt.md); o botão
 *                               segurado por 5 s faz o mesmo que `EchoFiBle start`
 * Habilite com `startDriver EchoFi` (ponha no comando de inicialização).
 * Certificado do ar: echofi/client.pem e echofi/client.key no LittleFS
 * (a página envia pelo /api/lfs/ do OpenBeken). Nenhum POST ao ar sai daqui. */
#include "../../new_common.h"
#include "../../new_pins.h"
#include "../../new_cfg.h"
#include "../../cmnds/cmd_public.h"
#include "../../logging/logging.h"
#include "../../httpserver/new_http.h"
#include "../../hal/hal_wifi.h"
#include "../../hal/hal_pins.h"
#include "../drv_local.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "echofi_air.h"
#include "echofi_coap.h"
#include "echofi_settings.h"
#if ECHOFI_BLE
#include "echofi_ble.h"
#include "../../littlefs/our_lfs.h"
#endif
#include "echofi_web.h" /* gerado pelo build.sh a partir de web/index.html */

/* ---- entropia: o gerador aleatório do chip (bk_rand), não srand(tempo) ---- */
extern int bk_rand(void);
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void) data;
    for (size_t i = 0; i < len; i++) output[i] = (unsigned char) (bk_rand() >> 3);
    *olen = len;
    return 0;
}

static uint32_t millis_(void) { return (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS); }

/* ---- E/S do mbedTLS sobre um socket UDP conectado do lwip ---- */
static int net_send(void *ctx, const unsigned char *buf, size_t len)
{
    int r = send(*(int *) ctx, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static int net_recv_timeout(void *ctx, unsigned char *buf, size_t len, uint32_t ms)
{
    int fd = *(int *) ctx;
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(fd, &rs);
    int s = select(fd + 1, &rs, NULL, NULL, ms ? &tv : NULL);
    if (s == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    if (s < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    int r = recv(fd, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static int net_recv(void *ctx, unsigned char *buf, size_t len) { return net_recv_timeout(ctx, buf, len, 0); }

static void air_log(const char *m, int code)
{
    ADDLOG_ERROR(LOG_FEATURE_GENERAL, "EchoFi: %s falhou -0x%04x", m, (unsigned) -code);
}

/* ---- configuração e estado ---- */
#define CONFIG_FILE "echofi_config.json"
static echofi_settings_t g_set;
static char g_test_text[112];
static volatile int g_test_state; /* 0 parado, 1 rodando, 2 pronto */
static volatile int g_busy;
static size_t g_heap_min = (size_t) -1;
static char g_last[40];

static void heap_note(void)
{
    size_t h = xPortGetFreeHeapSize();
    if (h < g_heap_min) g_heap_min = h;
}

static void settings_load(void)
{
    echofi_settings_defaults(&g_set);
    byte *j = LFS_ReadFile(CONFIG_FILE);
    if (j) {
        if (echofi_settings_from_json(&g_set, (const char *) j) != 0) echofi_settings_defaults(&g_set);
        free(j);
    }
}

static int settings_save(void)
{
    char j[200];
    int n = echofi_settings_to_json(&g_set, j, sizeof j);
    return n > 0 && LFS_WriteFile(CONFIG_FILE, (const byte *) j, n, false) >= 0;
}

static int file_exists(const char *name)
{
    byte *b = LFS_ReadFile(name);
    if (!b) return 0;
    free(b);
    return 1;
}

/* ---- descoberta OCF (multicast + varredura unicast da /24), só leitura ---- */
typedef struct { char di[37]; char ip[16]; uint16_t port; } found_t;

static int discover(found_t *out, int max, const char *want_di)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) return 0;
    uint8_t pkt[64], rsp[400], token[8];
    int found = 0;
    for (int i = 0; i < 8; i++) token[i] = (uint8_t) (bk_rand() >> 4);
    size_t n = echofi_ocf_build_discovery(pkt, sizeof pkt, (uint16_t) bk_rand(), token);

    uint8_t ttl = 1;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(5683)};
    dst.sin_addr.s_addr = inet_addr("224.0.1.187");
    sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);

    uint32_t me = ntohl(inet_addr(HAL_GetMyIPString()));
    uint32_t base = me & 0xFFFFFF00u;
    for (uint32_t first = 1; first < 255; first += 8) {
        for (int round = 0; round < 2 && me; round++) { /* 1ª rodada resolve o ARP, 2ª entrega */
            for (uint32_t h = first; h < first + 8 && h < 255; h++) {
                if ((base | h) == me) continue;
                dst.sin_addr.s_addr = htonl(base | h);
                sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);
            }
            uint32_t end = millis_() + (round ? 250 : 150);
            while ((int32_t) (end - millis_()) > 0) {
                struct timeval tv = {0, 20000};
                fd_set rs;
                FD_ZERO(&rs);
                FD_SET(sock, &rs);
                if (select(sock + 1, &rs, NULL, NULL, &tv) <= 0) continue;
                struct sockaddr_in src;
                socklen_t sl = sizeof src;
                int r = recvfrom(sock, rsp, sizeof rsp, 0, (struct sockaddr *) &src, &sl);
                found_t f;
                if (r < 12 || found >= max || echofi_ocf_parse_discovery(rsp, (size_t) r, f.di, &f.port) != 0) continue;
                int dup = 0;
                for (int k = 0; k < found; k++) if (!strcmp(out[k].di, f.di)) dup = 1;
                if (dup) continue;
                inet_ntop(AF_INET, &src.sin_addr, f.ip, sizeof f.ip);
                out[found++] = f;
            }
        }
        if (want_di && found) {
            for (int k = 0; k < found; k++) if (!strcmp(out[k].di, want_di)) goto done;
        }
        if (found >= max) break;
    }
done:
    close(sock);
    return found;
}

/* ---- leitura do ar (tarefa própria: pilha grande) ---- */
static char t_ip[16];
static int t_port;
static char t_di[37];

static void test_set(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_test_text, sizeof g_test_text, fmt, ap);
    va_end(ap);
}

static void air_read_task(beken_thread_arg_t arg)
{
    (void) arg;
    size_t h0 = xPortGetFreeHeapSize();
    byte *cert = LFS_ReadFile("echofi/client.pem");
    byte *key = LFS_ReadFile("echofi/client.key");
    int fd = -1;
    if (!cert || !key) {
        test_set("faltam client.pem e client.key");
        goto out;
    }
    if (!t_ip[0]) { /* sem IP guardado: acha pelo di */
        found_t f[4];
        int n = discover(f, 4, t_di);
        for (int k = 0; k < n; k++) if (!strcmp(f[k].di, t_di)) { strcpy(t_ip, f[k].ip); t_port = f[k].port; }
        if (!t_ip[0]) { test_set("ar com esse di não apareceu na rede"); goto out; }
    }
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(t_port)};
    a.sin_addr.s_addr = inet_addr(t_ip);
    if (fd < 0 || connect(fd, (struct sockaddr *) &a, sizeof a) != 0) {
        test_set("socket UDP para %s:%d falhou", t_ip, t_port);
        goto out;
    }
    echofi_air_cfg_t cfg = {.io_ctx = &fd, .io_send = net_send, .io_recv = net_recv,
                            .io_recv_timeout = net_recv_timeout, .millis = millis_,
                            .cert_pem = (const char *) cert, .key_pem = (const char *) key,
                            .log = air_log};
    static echofi_air_t air; /* grande: fora da pilha */
    uint32_t t0 = millis_();
    if (echofi_air_open(&air, &cfg) != 0) {
        test_set("handshake DTLS falhou (porta ou certificado)");
        goto out;
    }
    heap_note();
    size_t h1 = xPortGetFreeHeapSize();
    char di[37] = "", nome[48] = "";
    int info = echofi_air_read_info(&air, di, nome, sizeof nome);
    int p = echofi_air_read_power(&air);
    echofi_air_close(&air);
    int match = info == 0 && (t_di[0] == 0 || !strcmp(di, t_di));
    test_set("handshake %u ms · %s · %s", (unsigned) (millis_() - t0),
             info != 0 ? "/oic/d falhou" : (match ? "di confere" : "ATENÇÃO: di diferente, é outro ar"),
             p < 0 ? "estado: falhou" : (p ? "ar ligado" : "ar desligado"));
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: %s; heap livre %u -> %u (DTLS usa %u)", g_test_text,
                (unsigned) h0, (unsigned) h1, (unsigned) (h0 - h1));
out:
    if (fd >= 0) close(fd);
    free(cert);
    free(key);
    heap_note();
    g_test_state = 2;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

static int start_air_read(const char *ip, int port, const char *di)
{
    if (g_busy) return -1;
    strncpy(t_ip, ip, sizeof t_ip - 1);
    t_ip[sizeof t_ip - 1] = 0;
    strncpy(t_di, di, sizeof t_di - 1);
    t_di[sizeof t_di - 1] = 0;
    t_port = port;
    g_busy = 1;
    g_test_state = 1;
    g_test_text[0] = 0;
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiAir",
                           (beken_thread_function_t) air_read_task, 8192, 0) != kNoErr) {
        g_busy = 0;
        g_test_state = 0;
        return -1;
    }
    return 0;
}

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

static int api_state(http_request_t *r)
{
    char *j = malloc(768);
    if (!j) return json_reply(r, 500, "{}");
    char cfgj[200];
    echofi_settings_to_json(&g_set, cfgj, sizeof cfgj);
    heap_note();
    /* porta e pilhas: sem leitura até o sensor existir (fase 1 liga o ímã e o ADC) */
    snprintf(j, 768,
             "{\"door\":\"unknown\",\"door_s\":0,\"battery_mv\":-1,\"last\":\"%s\",\"heap\":%u,\"heap_min\":%u,"
             "\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s},\"cfg\":%s,"
             "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"}}",
             g_last, (unsigned) xPortGetFreeHeapSize(), (unsigned) g_heap_min,
             CFG_GetWiFiSSID(), HAL_GetMyIPString(), HAL_GetWifiStrength(),
             Main_HasWiFiConnected() ? "true" : "false", cfgj,
             file_exists("echofi/client.pem") ? "true" : "false",
             file_exists("echofi/client.key") ? "true" : "false",
             g_test_state == 1 ? "running" : (g_test_state == 2 ? "done" : "idle"), g_test_text);
    json_reply(r, 200, j);
    free(j);
    return 0;
}

static int api_scan(http_request_t *r)
{
    found_t *f = malloc(6 * sizeof(found_t));
    char *j = malloc(768);
    if (!f || !j) { free(f); free(j); return json_reply(r, 500, "{}"); }
    int n = discover(f, 6, NULL), len = snprintf(j, 768, "{\"found\":[");
    for (int i = 0; i < n && len < 640; i++)
        len += snprintf(j + len, 768 - len, "%s{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"name\":\"Ar-condicionado\"}",
                        i ? "," : "", f[i].di, f[i].ip, (unsigned) f[i].port);
    snprintf(j + len, 768 - len, "]}");
    json_reply(r, 200, j);
    free(f);
    free(j);
    return 0;
}

static int echofi_http(http_request_t *r)
{
    const char *u = r->url; /* "echofi", "echofi/api/state", ... */
    if (!strncmp(u, "echofi/api/state", 16)) return api_state(r);
    if (!strncmp(u, "echofi/api/air/scan", 19)) return api_scan(r);
    if (r->method == HTTP_POST) {
        if (!strncmp(u, "echofi/api/config", 17)) {
            char body[256];
            int n = r->bodylen < (int) sizeof body - 1 ? r->bodylen : (int) sizeof body - 1;
            if (n <= 0) return json_reply(r, 400, "{}");
            memcpy(body, r->bodystart, n);
            body[n] = 0;
            if (echofi_settings_from_json(&g_set, body) != 0 || !settings_save()) return json_reply(r, 400, "{}");
            return json_reply(r, 200, "{}");
        }
        if (!strncmp(u, "echofi/api/air/test", 19)) {
            if (!g_set.ip[0] && !g_set.di[0]) return json_reply(r, 400, "{}");
            return json_reply(r, start_air_read(g_set.ip, g_set.port, g_set.di) == 0 ? 200 : 409, "{}");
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


/* ---- Bluetooth LE de configuração (protocolo em echofi_ble_proto.c) ---- */
#if ECHOFI_BLE
#define BTN_HOLD_S 5
#define BLE_PASS_FILE "echofi_ble_pass" /* senha do Bluetooth; sem o arquivo vale a de fábrica */
static char g_wifi_ssid[33], g_wifi_pass[64]; /* guardado até o SAVE */
static int g_wifi_staged;

static int ble_get_state(void *ctx, char *out, size_t max)
{
    (void) ctx;
    char cfgj[200], ssid[72];
    echofi_settings_to_json(&g_set, cfgj, sizeof cfgj);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    int n = snprintf(out, max,
                     "{\"ok\":true,\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s,\"staged\":%s},\"cfg\":%s,"
                     "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%.80s\"},\"pass_default\":%s,\"heap\":%u,\"left\":%u}",
                     ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(), Main_HasWiFiConnected() ? "true" : "false",
                     g_wifi_staged ? "true" : "false", cfgj, file_exists("echofi/client.pem") ? "true" : "false",
                     file_exists("echofi/client.key") ? "true" : "false",
                     g_test_state == 1 ? "running" : (g_test_state == 2 ? "done" : "idle"), g_test_text,
                     file_exists(BLE_PASS_FILE) ? "false" : "true", (unsigned) xPortGetFreeHeapSize(), EchoFiBle_SecondsLeft());
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int ble_get_pass(void *ctx, char *out, size_t max)
{
    (void) ctx;
    byte *b = LFS_ReadFile(BLE_PASS_FILE);
    if (!b) return 0;
    size_t n = strnlen((const char *) b, max - 1);
    memcpy(out, b, n);
    out[n] = 0;
    memset(b, 0, n);
    free(b);
    return (int) n;
}

static int ble_set_pass(void *ctx, const char *pass)
{
    (void) ctx;
    return LFS_WriteFile(BLE_PASS_FILE, (const byte *) pass, (int) strlen(pass), false) >= 0 ? 0 : -1;
}

static void ble_random(void *ctx, uint8_t *out, size_t n)
{
    (void) ctx;
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t) (bk_rand() >> 3);
}

static int ble_set_wifi(void *ctx, const char *ssid, const char *pass)
{
    (void) ctx;
    snprintf(g_wifi_ssid, sizeof g_wifi_ssid, "%s", ssid);
    snprintf(g_wifi_pass, sizeof g_wifi_pass, "%s", pass);
    g_wifi_staged = 1;
    return 0;
}

static int ble_set_cfg(void *ctx, const char *json)
{
    (void) ctx;
    return (echofi_settings_from_json(&g_set, json) == 0 && settings_save()) ? 0 : -1;
}

static int ble_put_file(void *ctx, int slot, const uint8_t *data, size_t len)
{
    (void) ctx;
    init_lfs(1);
    if (!lfs_present()) return -1;
    lfs_mkdir(&lfs, "echofi"); /* já existir não é erro */
    return LFS_WriteFile(slot == EFB_SLOT_PEM ? "echofi/client.pem" : "echofi/client.key", data, (int) len, false) >= 0 ? 0 : -1;
}

static int ble_scan(void *ctx, char *out, size_t max)
{
    (void) ctx;
    found_t *f = malloc(5 * sizeof(found_t));
    if (!f) return -1;
    int n = discover(f, 5, NULL), len = snprintf(out, max, "{\"ok\":true,\"found\":[");
    for (int i = 0; i < n && len + 120 < (int) max; i++)
        len += snprintf(out + len, max - len, "%s{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u}", i ? "," : "", f[i].di, f[i].ip,
                        (unsigned) f[i].port);
    len += snprintf(out + len, max - len, "]}");
    free(f);
    return len < (int) max ? len : -1;
}

static int ble_test(void *ctx)
{
    (void) ctx;
    if (!g_set.ip[0] && !g_set.di[0]) return 2; /* escolha o ar antes */
    return start_air_read(g_set.ip, g_set.port, g_set.di) == 0 ? 0 : 1;
}

static int ble_save(void *ctx)
{
    (void) ctx;
    if (g_wifi_staged) {
        CFG_SetWiFiSSID(g_wifi_ssid);
        CFG_SetWiFiPass(g_wifi_pass);
        HAL_DisableEnhancedFastConnect(); /* rede nova: sem atalho de canal/chave */
    }
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    RESET_ScheduleModuleReset(2); /* salva e reinicia daqui a 2 s (a resposta sai antes) */
    return 0;
}

static void ble_exit(void *ctx)
{
    (void) ctx;
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    g_wifi_staged = 0;
}

/* send, id, seconds_left e exit_ ficam por conta de echofi_ble.c (exit_ chama este antes) */
static const efb_host_t g_ble_host = {NULL, NULL, NULL, ble_get_state, ble_set_wifi, ble_set_cfg, ble_put_file,
                                      ble_scan, ble_test, ble_save, ble_exit, NULL,
                                      ble_get_pass, ble_set_pass, ble_random};

static void ble_start(void)
{
    int r = EchoFiBle_Start(&g_ble_host);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: Bluetooth %s",
                r == 0 ? "ligado" : (r == 1 ? "já estava ligado" : "não ligou (memória, ou já houve uma sessão neste boot: reinicie)"));
}

extern bool BTN_ShouldInvert(int index); /* new_pins.c */

/* botão (pino com função Button): segurado BTN_HOLD_S segundos seguidos liga o Bluetooth */
static int button_pressed(void)
{
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (role == IOR_Button || role == IOR_Button_n || role == IOR_Button_pd || role == IOR_Button_pd_n) {
            int v = HAL_PIN_ReadDigitalInput(i);
            if (BTN_ShouldInvert(i) ? v : !v) return 1;
        }
    }
    return 0;
}

static commandResult_t CMD_Ble(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "stop")) EchoFiBle_Stop();
    else if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "resetpass")) {
        init_lfs(1);
        lfs_remove(&lfs, BLE_PASS_FILE); /* volta à senha de fábrica */
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: senha do Bluetooth voltou à de fábrica");
    }
    else ble_start();
    return CMD_RES_OK;
}
#endif /* ECHOFI_BLE */

/* ---- comandos ---- */
static commandResult_t CMD_AirRead(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_CheckArgsCountAndPrintWarning(cmd, 1)) return CMD_RES_NOT_ENOUGH_ARGUMENTS;
    int port = Tokenizer_GetArgsCount() > 1 ? Tokenizer_GetArgInteger(1) : 49154;
    return start_air_read(Tokenizer_GetArg(0), port, "") == 0 ? CMD_RES_OK : CMD_RES_ERROR;
}

static commandResult_t CMD_Heap(const void *context, const char *cmd, const char *args, int flags)
{
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: heap livre %u (mínimo visto %u)", (unsigned) xPortGetFreeHeapSize(),
                (unsigned) g_heap_min);
    return CMD_RES_OK;
}

void EchoFi_Init(void)
{
    settings_load();
    CMD_RegisterCommand("EchoFiHeap", CMD_Heap, NULL);
    CMD_RegisterCommand("EchoFiAirRead", CMD_AirRead, NULL);
#if ECHOFI_BLE
    CMD_RegisterCommand("EchoFiBle", CMD_Ble, NULL);
#endif
    HTTP_RegisterCallback("/echofi", HTTP_ANY, echofi_http, 1);
}

void EchoFi_OnEverySecond(void)
{
    heap_note();
#if ECHOFI_BLE
    static int held;
    if (EchoFiBle_Active()) {
        /* acordado enquanto o app configura: sem deep sleep (ver README, "Bluetooth") */
        if (DRV_IsRunning("DoorSensor")) CMD_ExecuteCommand("DSTime clear", 0);
        held = 0;
    } else if (button_pressed()) {
        if (++held == BTN_HOLD_S) ble_start();
    } else {
        held = 0;
    }
#endif
}

#endif
