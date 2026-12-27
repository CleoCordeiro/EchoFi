/* Driver EchoFi: página de configuração (/echofi), leitura do ar e comandos.
 *   EchoFiHeap                  heap livre agora
 *   EchoFiAirRead <ip> [porta]  handshake DTLS + GET /oic/d + GET /power/vs/0 (só leitura)
 *   EchoFiBle [start|stop|resetpass]  Bluetooth LE de configuração (docs/ble-gatt.md); o botão
 *                               segurado por 5 s faz o mesmo que `EchoFiBle start`
 * Porta: lê o ímã, dorme entre eventos e desliga o ar pela regra de echofi_logic (porta ainda
 * aberta depois de wait_s). Inicia sozinho quando há um pino com papel DoorSensorWithDeepSleep;
 * sem esse pino, `startDriver EchoFi` só abre a página.
 * Certificado do ar: echofi/client.pem e echofi/client.key no LittleFS (a página envia pelo
 * /api/lfs/ do OpenBeken); sem eles, a cópia embutida na compilação local, se houver
 * (ECHOFI_CERT_DIR no build.sh).
 * De fábrica (BK7238): ímã no P22 com puxada para cima e botão no P14.
 * O único POST ao ar é o de desligar, em air_off_task.
 * Nuvem: com um dono configurado, cada abertura/fechamento e cada desligamento vão ao Firebase
 * (echofi_cloud.h, docs/firebase.md). Antes de desligar o ar, o sensor busca a automação mais
 * nova; sem resposta em ECHOFI_FETCH_MAX_S, age com a gravada. O resto da nuvem é secundário. */
#include "../../new_common.h"
#include "../../new_pins.h"
#include "../../new_cfg.h"
#include "../../cmnds/cmd_public.h"
#include "../../logging/logging.h"
#include "../../httpserver/new_http.h"
#include "../../hal/hal_wifi.h"
#include "../../hal/hal_pins.h"
#include "../../hal/hal_ota.h"
#include "../../hal/hal_flashVars.h"
#include "../drv_local.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include <errno.h>
#include "echofi_air.h"
#include "echofi_cloud.h"
#include "echofi_coap.h"
#include "echofi_door.h"
#include "echofi_hold.h"
#include "echofi_led.h"
#include "echofi_settings.h"
#include "echofi_storage.h"
#include "echofi_text.h"
#if PLATFORM_BK7238
#define LED_PIN 15
#define DOOR_PIN_FACTORY 22
#define BTN_PIN_FACTORY 14
#define BATT_EN_PIN 23  /* em 1 liga o divisor das pilhas */
/* P20 (ADC3): metade da tensão das pilhas. O firmware original pede o canal de índice 2, que no
 * adaptador da Tuya é o canal 3 do conversor, ou seja o P20, e não o P24 (ADC2). */
#define BATT_ADC_PIN 20
#include "../../hal/hal_adc.h"
#include <include.h>
#include <saradc_pub.h>
#define BATT_EVERY_S 60
#endif
#if ECHOFI_BLE
#include "echofi_ble.h"
#endif
#include "../../littlefs/our_lfs.h"
#include "echofi_web.h" /* gerado pelo build.sh a partir de web/index.html */
#include "echofi_cred.h" /* gerado pelo build.sh; vazio sem ECHOFI_CERT_DIR */

/* ---- entropia: o gerador aleatório do chip (bk_rand), não srand(tempo) ---- */
extern int bk_rand(void);
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void) data;
    for (size_t i = 0; i < len; i++) output[i] = (unsigned char) (bk_rand() >> 3);
    *olen = len;
    return 0;
}

/* echofi_ota_hal.inc: há uma atualização sendo recebida */
extern int echofi_ota_active(void);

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
    ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: %s falhou -0x%04x", m, (unsigned) -code);
}

/* ---- configuração e estado ---- */
#define CONFIG_FILE "echofi_config.json"
static echofi_settings_t g_set; /* trocado só por settings_update; fora da tarefa de 1 s, ler com settings_get */
static SemaphoreHandle_t g_set_lock;
static echofi_led_t g_led; /* a página e o Bluetooth pedem a piscada de confirmação */
static char g_test_text[112];
static volatile int g_test_state; /* 0 parado, 1 rodando, 2 pronto */
static volatile int g_busy;
static size_t g_heap_min = (size_t) -1;
static char g_last[40];
static volatile int g_cloud_abort; /* o ar vai começar: o envio à nuvem desiste */
static int g_batt_mv = -1;
static int g_reconfigure; /* os ajustes mudaram: conferir de novo se há ar e chave */
static void cloud_load(void);

/* Para medir o gasto de pilha: quantas vezes acordou e quanto durou o ciclo anterior. Gravado uma
 * vez por ciclo, ao dormir (um ciclo que trava não entra). */
#define DIAG_FILE "echofi_diag"
static struct { uint32_t wakes, awake_s; } g_diag;

/* Só os despertares pelo relógio (conferir o ar): quantos, quanto tempo acordado e no que deu. */
#define CHECKS_FILE "echofi_checks"
static struct { uint32_t n, total_ms, max_ms, last_ms, off, fail; } g_checks;

static void diag_load(void)
{
    echofi_storage_read_exact(DIAG_FILE, &g_diag, sizeof g_diag); /* de outro tamanho: começa do zero */
    g_diag.wakes++;
    echofi_storage_read_exact(CHECKS_FILE, &g_checks, sizeof g_checks);
}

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

/* Firmware anterior (cache de 16 B) deixava cada um destes num bloco de 4 KB. Regravar libera o bloco. */
static void shrink_file(const char *name)
{
    struct lfs_info info;
    if (!lfs_present() || lfs_stat(&lfs, name, &info) < 0 || info.size <= 16 || info.size > 512) return;
    byte *b = LFS_ReadFile(name);
    if (!b) return;
    if (echofi_storage_write(name, b, (int) info.size) != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não regravou %s", name);
    free(b);
}

static echofi_settings_t settings_get(void)
{
    xSemaphoreTake(g_set_lock, portMAX_DELAY);
    echofi_settings_t s = g_set;
    xSemaphoreGive(g_set_lock);
    return s;
}

enum { SETTINGS_OK = 0, SETTINGS_EINVAL = -1, SETTINGS_EWRITE = -2 };
typedef int (*settings_edit_t)(echofi_settings_t *s, const void *ctx); /* 0 = aceitar */

/* Muda uma cópia, grava e só depois troca os ajustes em uso, sem outra tarefa no meio. */
static int settings_update(settings_edit_t edit, const void *ctx)
{
    xSemaphoreTake(g_set_lock, portMAX_DELAY);
    echofi_settings_t s = g_set;
    int r = SETTINGS_EINVAL;
    if (edit(&s, ctx) == 0) {
        char j[200];
        int n = echofi_settings_to_json(&s, j, sizeof j);
        r = SETTINGS_EWRITE;
        if (n > 0 && echofi_storage_write(CONFIG_FILE, j, n) == 0) {
            g_set = s;
            r = SETTINGS_OK;
        }
    }
    xSemaphoreGive(g_set_lock);
    return r;
}

static int edit_json(echofi_settings_t *s, const void *json) { return echofi_settings_from_json(s, json); }
static int edit_remote(echofi_settings_t *s, const void *json) { return echofi_settings_from_remote(s, json); }

static int file_exists(const char *name)
{
    byte *b = LFS_ReadFile(name);
    if (!b) return 0;
    free(b);
    return 1;
}

/* Certificado e chave do ar. O arquivo no LittleFS (página ou Bluetooth) vale mais que a cópia
 * embutida, que fica só na memória do programa: não é copiada para o LittleFS. */
static byte *cred_read(const char *name, const char *built_in)
{
    byte *b = LFS_ReadFile(name);
    if (b || !built_in[0]) return b;
    size_t n = strlen(built_in) + 1;
    b = malloc(n);
    if (b) memcpy(b, built_in, n);
    return b;
}

static int cred_has(const char *name, const char *built_in)
{
    return built_in[0] || file_exists(name);
}

/* ---- descoberta OCF (multicast + varredura unicast da /24), só leitura ---- */
#define FOUND_MAX 16       /* aparelhos Samsung na rede, antes de separar os ar-condicionados */
#define LATE_MS 3000       /* depois da varredura: há ar que leva 2 a 3 s para responder */
#define KIND_TRIES 3
#define KIND_WAIT_MS 1500  /* por tentativa de GET /oic/d */

/* 1 = chegou um datagrama em até 20 ms. */
static int udp_poll(int sock, uint8_t *buf, size_t max, size_t *n, struct sockaddr_in *src)
{
    struct timeval tv = {0, 20000};
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(sock, &rs);
    if (select(sock + 1, &rs, NULL, NULL, &tv) <= 0) return 0;
    socklen_t sl = sizeof *src;
    int r = recvfrom(sock, buf, max, 0, (struct sockaddr *) src, &sl);
    if (r <= 0) return 0;
    *n = (size_t) r;
    return 1;
}

/* Junta as respostas que chegarem em `ms`. Com want_di, só guarda esse e para quando achar. */
static int collect(int sock, uint32_t ms, echofi_found_t *out, int found, int max, const char *want_di)
{
    uint8_t rsp[400];
    uint32_t end = millis_() + ms;
    while ((int32_t) (end - millis_()) > 0 && !(want_di && found)) {
        struct sockaddr_in src;
        size_t r;
        echofi_found_t f;
        if (!udp_poll(sock, rsp, sizeof rsp, &r, &src)) continue;
        if (r < 12 || found >= max || echofi_ocf_parse_discovery(rsp, r, f.di, &f.port) != 0 || !f.port) continue;
        if (want_di && strcmp(f.di, want_di)) continue;
        int dup = 0;
        for (int k = 0; k < found; k++) if (!strcmp(out[k].di, f.di)) dup = 1;
        if (dup) continue;
        inet_ntop(AF_INET, &src.sin_addr, f.ip, sizeof f.ip);
        out[found++] = f;
    }
    return found;
}

static int discover(echofi_found_t *out, int max, const char *want_di)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) return 0;
    uint8_t pkt[64], token[8];
    int found = 0;
    for (int i = 0; i < 8; i++) token[i] = (uint8_t) (bk_rand() >> 4);
    size_t n = echofi_ocf_build_discovery(pkt, sizeof pkt, (uint16_t) bk_rand(), token,
                                          ECHOFI_RT_DOXM);

    uint8_t ttl = 1;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(5683)};
    dst.sin_addr.s_addr = inet_addr("224.0.1.187");
    sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);

    uint32_t me = ntohl(inet_addr(HAL_GetMyIPString()));
    uint32_t base = me & 0xFFFFFF00u;
    for (uint32_t first = 1; first < 255 && !(want_di && found) && found < max; first += 8) {
        for (int round = 0; round < 2 && me; round++) { /* 1ª rodada resolve o ARP, 2ª entrega */
            for (uint32_t h = first; h < first + 8 && h < 255; h++) {
                if ((base | h) == me) continue;
                dst.sin_addr.s_addr = htonl(base | h);
                sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);
            }
            found = collect(sock, round ? 250 : 150, out, found, max, want_di);
        }
    }
    found = collect(sock, LATE_MS, out, found, max, want_di); /* os lentos do fim da varredura */
    close(sock);
    return found;
}

/* Deixa em `f` só quem se declara ar-condicionado em GET /oic/d (sem segurança, porta 5683, só
 * leitura). Pergunta a todos de uma vez; quem não responde fica de fora. */
static int only_ac(echofi_found_t *f, int n)
{
    static const char *const path[] = {"oic", "d"};
    uint8_t *rsp = malloc(768);
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    uint8_t token[ECHOFI_COAP_TOKEN_LEN], req[32], kind[FOUND_MAX] = {0}; /* 0 sem resposta, 1 ar, 2 outro */
    uint16_t mid = (uint16_t) bk_rand();
    int answered = 0, kept = 0;
    for (int i = 0; i < ECHOFI_COAP_TOKEN_LEN; i++) token[i] = (uint8_t) (bk_rand() >> 4);
    size_t len = echofi_coap_build_get(req, sizeof req, mid, token, path, 2);
    if (len) req[0] = (uint8_t) ((req[0] & 0xCF) | 0x10); /* NON, como o app */
    for (int t = 0; rsp && sock >= 0 && len && t < KIND_TRIES && answered < n; t++) {
        for (int i = 0; i < n; i++) {
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(5683)};
            a.sin_addr.s_addr = inet_addr(f[i].ip);
            if (!kind[i]) sendto(sock, req, len, 0, (struct sockaddr *) &a, sizeof a);
        }
        uint32_t end = millis_() + KIND_WAIT_MS;
        while ((int32_t) (end - millis_()) > 0 && answered < n) {
            struct sockaddr_in src;
            size_t r;
            echofi_rsp_t o;
            if (!udp_poll(sock, rsp, 768, &r, &src)) continue;
            if (echofi_coap_parse(rsp, r, mid, token, &o) != ECHOFI_RSP_DATA || o.code != 205) continue;
            for (int i = 0; i < n; i++) { /* a resposta pode sair de outra porta do mesmo aparelho */
                if (kind[i] || inet_addr(f[i].ip) != src.sin_addr.s_addr) continue;
                kind[i] = echofi_oic_is_ac(o.payload, o.payload_len) ? 1 : 2;
                answered++;
            }
        }
    }
    for (int i = 0; i < n; i++) if (kind[i] == 1) f[kept++] = f[i];
    if (sock >= 0) close(sock);
    free(rsp);
    return kept;
}

/* Busca para a página e o Bluetooth: só ar-condicionado, com o nome guardado no sensor. */
static int scan_json(const char *head, char *out, size_t max)
{
    echofi_found_t *f = malloc(FOUND_MAX * sizeof *f);
    if (!f) return -1;
    int n = only_ac(f, discover(f, FOUND_MAX, NULL));
    byte *names = LFS_ReadFile(ECHOFI_NAMES_FILE);
    int len = echofi_found_to_json(f, n, (const char *) names, head, out, max);
    free(names);
    free(f);
    return len;
}

/* ---- leitura do ar (tarefa própria: pilha grande) ---- */
/* O pedido em curso. Só quem conseguiu a vez em air_claim() escreve aqui e em g_air. */
static struct { char ip[16]; int port; char di[37]; } g_req;
/* endereço novo do ar, achado pela busca do desligamento */
static struct { char ip[16]; int port; char di[37]; } g_found;

/* Uma conversa com o ar por vez: testa e marca sem outra tarefa no meio. 1 = a vez é sua. */
static int air_claim(void)
{
    GLOBAL_INT_DECLARATION();
    GLOBAL_INT_DISABLE();
    int got = !g_busy;
    g_busy = 1;
    GLOBAL_INT_RESTORE();
    return got;
}

static void test_set(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_test_text, sizeof g_test_text, fmt, ap);
    va_end(ap);
    echofi_utf8_trim(g_test_text);
}

/* Conversa com o ar: uma por vez (g_busy). Grande, por isso fora da pilha. */
static echofi_air_t g_air;
static int g_air_fd = -1;

static void sleep_ms_(uint32_t ms) { rtos_delay_milliseconds(ms); }

/* Passo que falhou na última conversa, para o estado e o texto do teste (sobrevive ao sono). */
#define ERR_FILE "echofi_err"
static char g_err[48];

static void err_set(const char *step, int code)
{
    if (!step) g_err[0] = 0;
    else if (code < 0) snprintf(g_err, sizeof g_err, "%s -0x%04x, heap %u", step, (unsigned) -code, (unsigned) xPortGetFreeHeapSize());
    else snprintf(g_err, sizeof g_err, "%s %d, heap %u", step, code, (unsigned) xPortGetFreeHeapSize());
}

static void err_save(void)
{
    if (g_err[0]) {
        if (echofi_storage_write(ERR_FILE, g_err, (int) strlen(g_err)) != 0)
            ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não gravou %s", ERR_FILE);
    } else if (file_exists(ERR_FILE)) lfs_remove(&lfs, ERR_FILE);
}

/* Handshake com g_req.ip:port. 0 = ok, -1 = socket, -2 = DTLS (ver g_air.step e g_air.code). */
static int air_connect(const char *cert, const char *key)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(g_req.port)};
    a.sin_addr.s_addr = inet_addr(g_req.ip);
    g_air.step = "socket UDP";
    g_air.code = 0;
    g_air_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_air_fd < 0) return -1;
    if (connect(g_air_fd, (struct sockaddr *) &a, sizeof a) == 0) {
        static echofi_air_cfg_t cfg; /* g_air guarda o ponteiro depois que esta função volta */
        cfg = (echofi_air_cfg_t) {.io_ctx = &g_air_fd, .io_send = net_send, .io_recv = net_recv,
                                  .io_recv_timeout = net_recv_timeout, .millis = millis_,
                                  .cert_pem = cert, .key_pem = key, .log = air_log, .sleep_ms = sleep_ms_};
        if (echofi_air_open(&g_air, &cfg) == 0) return 0;
        close(g_air_fd);
        g_air_fd = -1;
        return -2;
    }
    close(g_air_fd);
    g_air_fd = -1;
    return -1;
}

static void air_disconnect(void)
{
    echofi_air_close(&g_air);
    close(g_air_fd);
    g_air_fd = -1;
}

static void air_read_task(beken_thread_arg_t arg)
{
    (void) arg;
    size_t h0 = xPortGetFreeHeapSize();
    byte *cert = cred_read(ECHOFI_CERT_FILE, echofi_cred_pem);
    byte *key = cred_read(ECHOFI_KEY_FILE, echofi_cred_key);
    if (!cert || !key) {
        test_set("faltam client.pem e client.key");
        goto out;
    }
    if (!g_req.ip[0]) { /* sem IP guardado: acha pelo di */
        echofi_found_t f;
        if (discover(&f, 1, g_req.di)) { strcpy(g_req.ip, f.ip); g_req.port = f.port; }
        if (!g_req.ip[0]) { test_set("ar com esse di não apareceu na rede"); goto out; }
    }
    uint32_t t0 = millis_();
    int e = air_connect((const char *) cert, (const char *) key);
    if (e != 0) {
        err_set(g_air.step, g_air.code);
        if (e == -2) test_set("handshake DTLS falhou: %s", g_err);
        else test_set("socket UDP para %s:%d falhou", g_req.ip, g_req.port);
        goto out;
    }
    heap_note();
    size_t h1 = xPortGetFreeHeapSize();
    char di[37] = "", nome[48] = "";
    int info = echofi_air_read_info(&g_air, di, nome, sizeof nome);
    int p = echofi_air_read_power(&g_air);
    if (info != 0 || p < 0) err_set(g_air.step, g_air.code);
    else err_set(NULL, 0);
    air_disconnect();
    int match = info == 0 && (g_req.di[0] == 0 || !strcmp(di, g_req.di));
    test_set("handshake %u ms · %s · %s", (unsigned) (millis_() - t0),
             info != 0 ? "/oic/d falhou" : (match ? "di confere" : "ATENÇÃO: di diferente, é outro ar"),
             p < 0 ? g_err : (p ? "ar ligado" : "ar desligado"));
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: %s; heap livre %u -> %u (DTLS usa %u)", g_test_text,
                (unsigned) h0, (unsigned) h1, (unsigned) (h0 - h1));
out:
    free(cert);
    free(key);
    err_save();
    heap_note();
    g_test_state = 2;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

static int start_air_read(const char *ip, int port, const char *di)
{
    if (!air_claim()) return -1;
    snprintf(g_req.ip, sizeof g_req.ip, "%s", ip);
    snprintf(g_req.di, sizeof g_req.di, "%s", di);
    g_req.port = port;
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

static int is_button(int role)
{
    return role == IOR_Button || role == IOR_Button_n || role == IOR_Button_pd || role == IOR_Button_pd_n;
}

extern bool BTN_ShouldInvert(int index); /* new_pins.c */

/* Botão com pino conhecido: 1 apertado, 0 solto. -1 = nenhum pino tem a função Button. */
static int button_pressed(void)
{
    int found = -1;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (is_button(role)) {
            int v = HAL_PIN_ReadDigitalInput(i);
            if (BTN_ShouldInvert(i) ? v : !v) return 1;
            found = 0;
        }
    }
    return found;
}

/* ---- porta: ímã, sono e desligar o ar ---- */
#define DOOR_FILE "echofi_state" /* echofi_saved_t: sobrevive ao deep sleep */
#define CONFIG_CHECK_S 10
static echofi_door_t g_door;
static echofi_saved_t g_saved;
static int g_pin = -1;
static int g_sleeping;
static int g_sleep_level = -1; /* nível do ímã usado na decisão de dormir */
/* a porta mudou entre a decisão e o sono: o despertar de 1 s não é prazo vencido */
#define MOVED_FILE "echofi_moved"
static volatile int g_touched;
static int g_btn_busy; /* botão apertado, ou reinício pedido por ele: não dormir */
static volatile int g_air_result = ECHOFI_AIR_NONE;
static volatile int g_new_ip; /* g_found tem o ar em outro endereço */
static volatile int g_air_sent; /* a última conversa mandou o comando de desligar */
static int g_turned_off;        /* desligou de fato neste despertar */
static int g_recheck_wake;      /* nº da conferência periódica que acordou o sensor; 0 = não é uma */
static int g_periodic;          /* o pedido em curso é uma conferência periódica */

static void door_pin_setup(void)
{
    static const int roles[] = {IOR_DoorSensorWithDeepSleep, IOR_DoorSensorWithDeepSleep_NoPup,
                                IOR_DoorSensorWithDeepSleep_pd};
    for (int k = 0; k < 3 && g_pin < 0; k++) {
        g_pin = PIN_FindPinIndexForRole(roles[k], -1);
        if (g_pin < 0) continue;
        if (k == 0) HAL_PIN_Setup_Input_Pullup(g_pin);
        else if (k == 1) HAL_PIN_Setup_Input(g_pin);
        else HAL_PIN_Setup_Input_Pulldown(g_pin);
    }
}

static int door_read(void)
{
    if (g_pin < 0) return -1;
    return (HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0) ^ g_set.door_inv;
}

static void door_save(void)
{
    echofi_saved_t s = echofi_door_saved(&g_door);
    if (s.tries == g_saved.tries && s.in_air == g_saved.in_air && s.recheck == g_saved.recheck) return;
    byte b[3] = {s.tries, s.in_air, s.recheck};
    if (echofi_storage_write(DOOR_FILE, b, 3) == 0) g_saved = s;
    else ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não gravou %s", DOOR_FILE);
}

static void last_set(const char *t)
{
    strncpy(g_last, t, sizeof g_last - 1); /* só textos fixos: vão crus para o JSON */
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: %s", t);
}

/* Desliga o ar configurado. Tenta conectar no endereço guardado e, se não der, procura pelo di.
 * Só manda o comando ao aparelho cujo di é exatamente o configurado, e um POST só por chamada:
 * repetir é decisão da regra (retry_s, max_tries). Sem confirmação, reconecta e só LÊ o estado.
 * Nenhuma tentativa nova começa depois de AIR_DEADLINE_MS (a regra espera ECHOFI_AIR_MAX_S). */
#define AIR_TRIES 2 /* handshakes por endereço, e reconexões para conferir */
#define AIR_DEADLINE_MS 90000

/* Conecta e confere o di. 1 = é o ar configurado (fica conectado), 0 = é outro, -1 = falhou. */
static int air_open_ours(const char *cert, const char *key)
{
    if (air_connect(cert, key) != 0) {
        err_set(g_air.step, g_air.code);
        return -1;
    }
    heap_note();
    char di[37] = "", nome[48] = "";
    if (echofi_air_read_info(&g_air, di, nome, sizeof nome) != 0) {
        err_set(g_air.step, g_air.code);
        air_disconnect();
        return -1;
    }
    if (strcmp(di, g_req.di)) {
        err_set("di de outro ar", 0);
        air_disconnect();
        return 0;
    }
    return 1;
}

static void air_off_task(beken_thread_arg_t arg)
{
    (void) arg;
    int result = ECHOFI_AIR_FAIL, ours = 0;
    uint32_t t0 = millis_();
    byte *cert = cred_read(ECHOFI_CERT_FILE, echofi_cred_pem);
    byte *key = cred_read(ECHOFI_KEY_FILE, echofi_cred_key);
    if (!cert || !key) err_set("sem certificado", 0);
    else err_set("ar nao achado na rede", 0);
    for (int k = g_req.ip[0] ? 0 : 1; cert && key && k < 2 && !ours; k++) {
        if (k == 1) {
            echofi_found_t f;
            if (!discover(&f, 1, g_req.di)) break;
            strcpy(g_req.ip, f.ip);
            g_req.port = f.port;
        }
        /* na conferência periódica, um handshake por endereço: a próxima vem em 10 min */
        for (int t = 0; t < (g_periodic ? 1 : AIR_TRIES) && millis_() - t0 < AIR_DEADLINE_MS; t++) {
            if (t) rtos_delay_milliseconds(2000);
            int o = air_open_ours((const char *) cert, (const char *) key);
            if (o < 0) continue;
            if (o == 1) {
                ours = 1;
                if (k == 1) {
                    strcpy(g_found.ip, g_req.ip);
                    strcpy(g_found.di, g_req.di);
                    g_found.port = g_req.port;
                    g_new_ip = 1;
                }
                if (echofi_air_turn_off(&g_air) == 0) result = ECHOFI_AIR_OK;
                else err_set(g_air.step, g_air.code);
                g_air_sent = g_air.sent;
                air_disconnect();
            }
            break;
        }
    }
    /* achou o ar mas não confirmou: conversa nova, só leitura */
    for (int t = 0; ours && result != ECHOFI_AIR_OK && t < AIR_TRIES && millis_() - t0 < AIR_DEADLINE_MS; t++) {
        rtos_delay_milliseconds(2000);
        if (air_open_ours((const char *) cert, (const char *) key) != 1) continue;
        int p = echofi_air_read_power(&g_air);
        if (p == 0) result = ECHOFI_AIR_OK;
        else if (p < 0) err_set(g_air.step, g_air.code);
        else err_set("ar continua ligado", 0);
        air_disconnect();
    }
    free(cert);
    free(key);
    if (result == ECHOFI_AIR_OK) err_set(NULL, 0);
    else ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: desligar o ar: %s", g_err);
    err_save();
    heap_note();
    last_set(result != ECHOFI_AIR_OK ? "não consegui desligar o ar"
             : g_air_sent ? "porta aberta: ar desligado" : "porta aberta: ar já estava desligado");
    g_air_result = result;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

static void start_air_off(void)
{
    g_periodic = g_door.st.recheck != 0;
    g_air_sent = 0;
    if (!air_claim()) { /* um teste acabou de começar: a regra tenta de novo */
        g_air_result = ECHOFI_AIR_FAIL;
        return;
    }
    echofi_settings_t set = settings_get();
    strcpy(g_req.ip, set.ip);
    strcpy(g_req.di, set.di);
    g_req.port = set.port;
    g_new_ip = 0;
    g_cloud_abort = 1; /* o ar tem prioridade: o envio em curso desiste e é refeito depois */
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiOff",
                           (beken_thread_function_t) air_off_task, 8192, 0) != kNoErr) {
        g_air_result = ECHOFI_AIR_FAIL;
        g_busy = 0;
    }
}

/* Pinos de fábrica: só preenche o que falta. Não troca pino escolhido pela página ou pelo
 * Bluetooth, nem toma um pino que já tem outra função. */
static void factory_pins(void)
{
#ifdef DOOR_PIN_FACTORY
    int door = 0, btn = 0, changed = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int r = PIN_GetPinRoleForPinIndex(i);
        door |= r == IOR_DoorSensorWithDeepSleep || r == IOR_DoorSensorWithDeepSleep_NoPup ||
                r == IOR_DoorSensorWithDeepSleep_pd;
        btn |= r == IOR_Button || r == IOR_Button_n || r == IOR_Button_pd || r == IOR_Button_pd_n;
    }
    if (!door && PIN_GetPinRoleForPinIndex(DOOR_PIN_FACTORY) == IOR_None) {
        PIN_SetPinRoleForPinIndex(DOOR_PIN_FACTORY, IOR_DoorSensorWithDeepSleep);
        changed = 1;
    }
    if (!btn && PIN_GetPinRoleForPinIndex(BTN_PIN_FACTORY) == IOR_None) {
        PIN_SetPinRoleForPinIndex(BTN_PIN_FACTORY, IOR_Button);
        changed = 1;
    }
    if (changed) CFG_Save_SetupTimer();
#endif
}

static void door_init(void)
{
    factory_pins();
    door_pin_setup();
    cloud_load();
    byte *b = LFS_ReadFile(ERR_FILE);
    if (b) {
        snprintf(g_err, sizeof g_err, "%s", (const char *) b);
        free(b);
    }
    byte st[3] = {0, 0, 0}; /* o firmware anterior gravava 2 bytes */
    if (echofi_storage_read_exact(DOOR_FILE, st, 3) == 0 || echofi_storage_read_exact(DOOR_FILE, st, 2) == 0) {
        g_saved.tries = st[0];
        g_saved.in_air = st[1] <= 2 ? st[1] : 0;
        g_saved.recheck = st[2];
    }
    int moved = file_exists(MOVED_FILE);
    if (moved) {
        lfs_remove(&lfs, MOVED_FILE);
        if (g_rebootReason == 4) g_rebootReason = 3; /* para todos, foi o ímã */
    }
    if (g_rebootReason == 4) g_recheck_wake = g_saved.recheck;
    echofi_wake_t wake = echofi_door_wake(g_rebootReason, moved);
    /* energia ou reinício pedido: fica um tempo acordado para configurar; travamento, não */
    echofi_door_start(&g_door, &g_set.rule, &g_saved, wake, g_rebootReason == 0 || g_rebootReason == 1);
}

/* ---- nuvem (Firebase) ----
 * A tarefa EchoFiCloud só usa a rede; a flash é lida e gravada na thread de um segundo. */
#define OWNER_FILE "echofi_owner" /* uid de quem pode ler; sem o arquivo nada é enviado */
#define AUTH_FILE "echofi_auth"   /* echofi_auth_t: a identidade do sensor */
#define SENT_FILE "echofi_sent"   /* {porta já enviada (255 = nenhuma), desligamento pendente} */
#define CLOUD_HOLD_S 30           /* no máximo isto acordado, por mudança, esperando enviar */
#define CONNECT_MS 5000

static char g_owner[ECHOFI_UID_MAX];
static echofi_auth_t *g_auth;
static uint8_t g_sent[2] = {255, 0};
static volatile int g_cloud_busy, g_cloud_done; /* done: 1 = ok, -1 = falhou */
static echofi_cloud_res_t g_res;
/* Ajustes do Firebase: versao aplicada e se o banco já sabe. Sem o arquivo, nada aplicado. */
#define APPLIED_FILE "echofi_ajustes"
static struct { uint32_t version, reported; } g_applied = {0, 1};
static echofi_event_t g_event;
static char g_event_ip[16], g_event_owner[ECHOFI_UID_MAX], g_cloud_err[48];
static int g_cloud_fd = -1;
static int g_fetch;   /* busca antes do desligamento: 0 nada, 1 pedida, 2 em curso */
static int g_fetched; /* terminou: avisar a regra da porta */

static int auth_ready(void);
static void sent_save(void)
{
    if (echofi_storage_write(SENT_FILE, g_sent, 2) != 0)
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não gravou %s", SENT_FILE);
}
static void applied_save(void)
{
    if (echofi_storage_write(APPLIED_FILE, &g_applied, sizeof g_applied) != 0)
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não gravou %s", APPLIED_FILE);
}

static void cloud_load(void)
{
    byte *b = LFS_ReadFile(OWNER_FILE);
    if (b) {
        snprintf(g_owner, sizeof g_owner, "%s", (const char *) b);
        free(b);
    }
    if (g_owner[0]) auth_ready();
    echofi_storage_read_exact(APPLIED_FILE, &g_applied, sizeof g_applied);
    uint8_t sent[2];
    if (echofi_storage_read_exact(SENT_FILE, sent, 2) == 0) {
        g_sent[0] = sent[0];
        g_sent[1] = sent[1] < 3 ? sent[1] : 0;
    }
}

/* A identidade é três linhas: uid, refresh token e id token. */
static int auth_ready(void)
{
    if (g_auth) return 1;
    g_auth = malloc(sizeof *g_auth);
    if (!g_auth) return 0;
    memset(g_auth, 0, sizeof *g_auth);
    byte *b = LFS_ReadFile(AUTH_FILE);
    if (!b) return 1;
    char *uid = (char *) b, *ref = strchr(uid, '\n'), *tok = ref ? strchr(ref + 1, '\n') : NULL;
    if (ref && tok) {
        *ref++ = 0;
        *tok++ = 0;
        snprintf(g_auth->uid, sizeof g_auth->uid, "%s", uid);
        snprintf(g_auth->refresh, sizeof g_auth->refresh, "%s", ref);
        snprintf(g_auth->id_token, sizeof g_auth->id_token, "%s", tok);
    }
    free(b);
    return 1;
}

static void auth_save(void)
{
    size_t max = sizeof *g_auth + 4;
    char *b = malloc(max);
    if (!b) return;
    int n = snprintf(b, max, "%s\n%s\n%s", g_auth->uid, g_auth->refresh, g_auth->id_token);
    if (echofi_storage_write(AUTH_FILE, b, n) != 0)
        snprintf(g_cloud_err, sizeof g_cloud_err, "sem espaço na memória do sensor");
    free(b);
}

static int owner_set(const char *uid)
{
    if (!strcmp(uid, g_owner)) return 0;
    if (echofi_storage_write(OWNER_FILE, uid, (int) strlen(uid)) != 0) {
        snprintf(g_cloud_err, sizeof g_cloud_err, "sem espaço na memória do sensor");
        return -1;
    }
    snprintf(g_owner, sizeof g_owner, "%s", uid);
    g_sent[0] = 255; /* dono novo: manda o estado atual */
    sent_save();
    g_applied.version = 0; /* e os ajustes dele valem, seja qual for a versao */
    g_applied.reported = 1;
    applied_save();
    return 0;
}

static int cloud_stop(void *ctx) { (void) ctx; return g_cloud_abort; }

static void cloud_close(void *ctx)
{
    (void) ctx;
    if (g_cloud_fd >= 0) close(g_cloud_fd);
    g_cloud_fd = -1;
}

/* DNS e TCP na porta 443, sem passar de CONNECT_MS no connect. */
static int cloud_open(void *ctx, const char *host)
{
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *a = NULL;
    if (getaddrinfo(host, "443", &hints, &a) != 0 || !a) return -1;
    int ok = 0;
    g_cloud_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_cloud_fd >= 0) {
        fcntl(g_cloud_fd, F_SETFL, fcntl(g_cloud_fd, F_GETFL, 0) | O_NONBLOCK);
        int r = connect(g_cloud_fd, a->ai_addr, a->ai_addrlen);
        ok = r == 0;
        for (int t = 0; !ok && errno == EINPROGRESS && t < CONNECT_MS / 200 && !cloud_stop(ctx); t++) {
            struct timeval tv = {0, 200000};
            fd_set ws;
            FD_ZERO(&ws);
            FD_SET(g_cloud_fd, &ws);
            if (select(g_cloud_fd + 1, NULL, &ws, NULL, &tv) > 0) {
                int e = 0;
                socklen_t el = sizeof e;
                getsockopt(g_cloud_fd, SOL_SOCKET, SO_ERROR, &e, &el);
                ok = e == 0;
                break;
            }
        }
    }
    freeaddrinfo(a);
    if (!ok) { cloud_close(ctx); return -1; }
    return 0;
}

static int cloud_send_io(void *ctx, const unsigned char *buf, size_t len)
{
    (void) ctx;
    int r = send(g_cloud_fd, buf, len, 0);
    if (r >= 0) return r;
    return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int cloud_recv_io(void *ctx, unsigned char *buf, size_t len, uint32_t ms)
{
    return net_recv_timeout(&g_cloud_fd, buf, len, ms);
}

static void cloud_task(beken_thread_arg_t arg)
{
    (void) arg;
    static const echofi_net_t net = {NULL, cloud_open, cloud_close, cloud_send_io, cloud_recv_io, millis_, cloud_stop};
    int r = echofi_cloud_send(&net, g_auth, &g_event, &g_res, g_cloud_err, sizeof g_cloud_err);
    if (r != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: nuvem: %s", g_cloud_err);
    heap_note();
    g_cloud_done = r == 0 ? 1 : -1;
    rtos_delete_thread(NULL);
}

/* Roda g_event na tarefa de rede. */
static int cloud_spawn(void)
{
    g_cloud_abort = 0;
    g_cloud_done = 0;
    g_cloud_busy = 1;
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiCloud",
                           (beken_thread_function_t) cloud_task, 8192, 0) != kNoErr) {
        g_cloud_busy = 0;
        return -1;
    }
    return 0;
}

static int cloud_start(int door)
{
    if (!auth_ready()) return -1;
    snprintf(g_event_owner, sizeof g_event_owner, "%s", g_owner);
    snprintf(g_event_ip, sizeof g_event_ip, "%s", HAL_GetMyIPString());
    g_event = (echofi_event_t) {.owner = g_event_owner, .ip = g_event_ip, .door = door,
                                .door_changed = door != g_sent[0], .battery_mv = g_batt_mv,
                                .battery_pct = echofi_battery_pct(g_batt_mv), .air = g_sent[1],
                                .wakes = g_diag.wakes, .awake_s = g_diag.awake_s, .reason = g_rebootReason,
                                .applied = g_applied.reported ? 0 : g_applied.version};
    return cloud_spawn();
}

/* Aplica os ajustes que vieram na resposta. 0 = nada a aplicar ou ainda não dá. */
static int remote_apply(void)
{
    uint32_t v = echofi_version_from_json(g_res.remote);
    if (!v || v == g_applied.version) return 0;
    int r = settings_update(edit_remote, g_res.remote);
    if (r != SETTINGS_OK) {
        snprintf(g_cloud_err, sizeof g_cloud_err, r == SETTINGS_EINVAL ? "ajuste inválido" : "sem espaço na memória do sensor");
        return 0;
    }
    g_applied.version = v;
    g_applied.reported = 0;
    applied_save();
    echofi_led_confirm(&g_led);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: ajustes %u aplicados", (unsigned) v);
    return 1;
}

/* Começa a busca pedida, assim que a rede da nuvem estiver livre. */
static void fetch_step(void)
{
    if (g_fetch != 1 || g_cloud_busy) return;
    g_event = (echofi_event_t) {.fetch_only = 1};
    snprintf(g_event_owner, sizeof g_event_owner, "%s", g_owner);
    if (auth_ready() && cloud_spawn() == 0) g_fetch = 2;
    else { g_fetch = 0; g_fetched = 1; }
}

/* Um passo por segundo. Devolve 1 enquanto vale a pena continuar acordado por causa da nuvem.
 * Falhou: desiste até a porta mudar de novo ou o sensor acordar outra vez (fica pendente). */
static int cloud_second(int raw)
{
    static int waited, gave_up, fresh, seen = -100;
    if (g_cloud_done) {
        if (g_res.auth_changed) auth_save();
        if (g_event.fetch_only) { /* não mexe no que está pendente de envio */
            if (g_cloud_done > 0) fresh = 1;
            if (g_fetch == 2) { g_fetch = 0; g_fetched = 1; }
        } else if (g_cloud_done > 0) {
            if (g_event.door >= 0) g_sent[0] = (uint8_t) g_event.door;
            if (g_sent[1] == g_event.air) g_sent[1] = 0;
            if (strcmp(g_event_owner, g_owner)) g_sent[0] = 255;
            sent_save();
            if (g_res.reported && g_event.applied == g_applied.version) {
                g_applied.reported = 1;
                applied_save();
            } else if (g_event.applied && !g_sent[1] && g_sent[0] == raw) {
                gave_up = 1; /* só a confirmação não entrou: tenta no próximo despertar */
            }
            fresh = 1;
        } else if (!g_cloud_abort) {
            gave_up = 1;
        }
        g_cloud_done = 0;
        g_cloud_busy = 0;
    }
    /* durante uma conversa com o ar os ajustes esperam: ela usa os que valiam ao começar */
    if (fresh && !g_busy) {
        fresh = 0;
        if (g_owner[0] && !strcmp(g_event_owner, g_owner) && remote_apply()) {
            waited = gave_up = 0;
            g_reconfigure = 1;
        }
    }
    fetch_step();
    /* não começa um envio que o desligamento, logo em seguida, iria cortar */
    if (g_fetch || g_fetched) return 1;
    if (!g_owner[0]) return g_cloud_busy;
    /* conferência periódica sem novidade: nada vai à nuvem. Pendência antiga só a cada 1 h. */
    if (!g_cloud_busy && g_recheck_wake > 1 && raw == 1 && !g_turned_off && g_applied.reported) return 0;
    int what = raw * 4 + g_sent[1];
    if (what != seen) { /* novidade (porta ou desligamento): tenta outra vez */
        seen = what;
        waited = gave_up = 0;
    }
    int pending = g_sent[1] || !g_applied.reported || (raw >= 0 && raw != g_sent[0]);
    if (g_cloud_busy) return 1;
    if (!pending) { waited = gave_up = 0; return 0; }
    if (g_busy) return 1; /* conversa com o ar: não conta como espera */
    if (gave_up || ++waited > CLOUD_HOLD_S) return 0;
    /* só com a leitura confirmada, e nunca durante uma conversa com o ar */
    if (Main_HasWiFiConnected() && g_door.open >= 0 && g_door.open == raw && cloud_start(raw) != 0)
        gave_up = 1;
    return 1;
}

static int edit_address(echofi_settings_t *s, const void *ctx)
{
    (void) ctx;
    if (strcmp(s->di, g_found.di)) return 1;
    strcpy(s->ip, g_found.ip);
    s->port = (uint16_t) g_found.port;
    return 0;
}

static void door_second(void)
{
    static int configured, check;
    if (g_sleeping) return;
    if (g_new_ip) { /* o ar mudou de endereço: guarda, se ainda é o mesmo ar */
        g_new_ip = 0;
        settings_update(edit_address, NULL);
    }
    int touched = g_touched;
    g_touched = 0;
    int result = g_air_result;
    if (result != ECHOFI_AIR_NONE) {
        g_air_result = ECHOFI_AIR_NONE;
        /* vai junto no próximo envio: só quando desligou de fato, ou falhou fora das
         * conferências periódicas (senão repetiria a cada 10 min) */
        int news = result == ECHOFI_AIR_OK ? (g_air_sent ? 1 : 0) : (g_periodic ? 0 : 2);
        if (result == ECHOFI_AIR_OK && g_air_sent) g_turned_off = 1;
        if (g_recheck_wake || g_rebootReason == 4) {
            g_checks.off += news == 1;
            g_checks.fail += result != ECHOFI_AIR_OK;
        }
        if (news) {
            g_sent[1] = (uint8_t) news;
            sent_save();
        }
    }
    int raw = door_read();
    int cloud_hold = cloud_second(raw);
    int fetched = g_fetched;
    g_fetched = 0;
    if (g_reconfigure) {
        g_reconfigure = 0;
        configured = 0;
        check = 0;
    }
    if (touched || (!configured && --check <= 0)) {
        check = CONFIG_CHECK_S;
        configured = settings_get().di[0] && cred_has(ECHOFI_CERT_FILE, echofi_cred_pem) && cred_has(ECHOFI_KEY_FILE, echofi_cred_key);
    }
    echofi_door_in_t in = {.open = raw, .configured = configured,
                           .can_send = Main_HasWiFiConnected() && !g_busy,
                           .keep_awake = g_busy || cloud_hold || OTA_GetProgress() != -1 || echofi_ota_active(),
                           .touched = touched, .air_result = result, .fetched = fetched};
#if ECHOFI_BLE
    if (EchoFiBle_Active() || g_btn_busy) in.keep_awake = 1;
#endif
    g_door.rule = settings_get().rule;
    echofi_door_out_t out = echofi_door_second(&g_door, &in);
    if (g_door.open == 0) g_fetch = g_fetched = 0;
    door_save(); /* antes de falar com o ar ou dormir */
    if (out.what == ECHOFI_DO_FETCH) {
        if (g_owner[0]) {
            g_fetch = 1;
            fetch_step();
        } else {
            g_fetched = 1; /* sem conta: vale a automação gravada */
        }
    } else if (out.what == ECHOFI_DO_AIR_OFF) {
        g_fetch = g_fetched = 0;
        start_air_off();
    } else if (out.what == ECHOFI_DO_SLEEP) {
        g_sleeping = 1;
        g_sleep_level = HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0;
        if ((g_sleep_level ^ settings_get().door_inv) != g_door.open) g_sleep_level ^= 1; /* já mudou */
        /* dormir de propósito é um boot que deu certo; sem isto, 5 aberturas curtas da porta
         * (menos de 30 s acordado) poriam o OpenBeken em modo de segurança, sem driver nenhum */
        HAL_FlashVars_SaveBootComplete();
        g_diag.awake_s = millis_() / 1000;
        echofi_storage_write(DIAG_FILE, &g_diag, sizeof g_diag);
        if (g_rebootReason == 4) {
            uint32_t ms = millis_();
            g_checks.n++;
            g_checks.total_ms += ms;
            g_checks.last_ms = ms;
            if (ms > g_checks.max_ms) g_checks.max_ms = ms;
            echofi_storage_write(CHECKS_FILE, &g_checks, sizeof g_checks);
        }
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: dormindo (%u s; 0 = só o ímã)", (unsigned) out.sleep_s);
        g_pinDeepSleepWakeUp = out.sleep_s;
        g_bWantPinDeepSleep = true;
    }
}

/* Chamada pelo remendo em new_pins.c (mesma tarefa do driver), logo antes de dormir, com a borda
 * que acorda já escolhida. Se a porta mudou desde a decisão, o sensor esperaria a mudança errada:
 * dorme só 1 s, para acordar e reavaliar. */
unsigned EchoFi_SleepCheck(unsigned sleep_s)
{
    if (!g_sleeping || g_pin < 0 || (HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0) == g_sleep_level) return sleep_s;
    /* sem a marca, o despertar pareceria prazo vencido e desligaria o ar na hora */
    if (echofi_storage_write(MOVED_FILE, "1", 1) != 0) return sleep_s;
    return 1;
}

/* ---- pilhas ---- */
static int g_batt_raw = -1;

/* Liga o divisor só durante a leitura, para não gastar pilha. Chamada em EchoFi_Init, antes do Wi-Fi:
 * com o rádio ligado a tensão das pilhas cai e a leitura sai baixa. */
static void battery_read(void)
{
#ifdef BATT_EN_PIN
    if (PIN_GetPinRoleForPinIndex(BATT_EN_PIN) != IOR_None || PIN_GetPinRoleForPinIndex(BATT_ADC_PIN) != IOR_None ||
        g_pin == BATT_EN_PIN || g_pin == BATT_ADC_PIN) return;
    HAL_PIN_Setup_Output(BATT_EN_PIN);
    HAL_PIN_SetOutputValue(BATT_EN_PIN, 1);
    /* como o firmware original: espera o divisor assentar, até 5 leituras seguidas quase iguais
     * (11 contagens = 10 mV no pino). Sem assentar em 0,5 s, vale a última. */
    int raw = -1, prev = -1, sum = 0, same = 0;
    for (int i = 0; i < 25 && same < 5; i++) {
        rtos_delay_milliseconds(20);
        raw = HAL_ADC_Read(BATT_ADC_PIN);
        if (raw > 0 && prev > 0 && raw - prev <= 11 && prev - raw <= 11) {
            same++;
            sum += raw;
        } else {
            same = raw > 0;
            sum = same ? raw : 0;
        }
        prev = raw;
    }
    HAL_PIN_SetOutputValue(BATT_EN_PIN, 0);
    if (same == 5) raw = sum / 5;
    g_batt_raw = raw;
#endif
}

/* Converte a leitura feita antes do Wi-Fi. Só mede de novo (a cada BATT_EVERY_S) se ela falhou. */
static void battery_second(void)
{
#ifdef BATT_EN_PIN
    static int wait;
    if (g_sleeping || g_batt_mv >= 0) return;
    g_batt_mv = echofi_battery_mv(g_batt_raw, saradc_val.low, saradc_val.high);
    if (g_batt_mv >= 0 || --wait > 0) return;
    wait = BATT_EVERY_S;
    battery_read();
#endif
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

#define STATE_MAX 1536
static int api_state(http_request_t *r)
{
    char *j = malloc(STATE_MAX);
    if (!j) return json_reply(r, 500, "{}");
    char cfgj[200], ssid[200];
    echofi_settings_t set = settings_get();
    echofi_settings_to_json(&set, cfgj, sizeof cfgj);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    heap_note();
    int n = snprintf(j, STATE_MAX,
             "{\"door\":\"%s\",\"door_s\":%u,\"battery_mv\":%d,\"battery_pct\":%d,\"last\":\"%s\",\"err\":\"%s\",\"heap\":%u,\"heap_min\":%u,"
             "\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s},\"cfg\":%s,"
             "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},"
             "\"cloud\":{\"id\":\"%s\",\"owner\":\"%s\",\"err\":\"%s\"},"
             "\"wakes\":%u,\"last_awake_s\":%u,\"reason\":%d,"
             "\"checks\":{\"n\":%u,\"total_ms\":%u,\"max_ms\":%u,\"last_ms\":%u,\"off\":%u,\"fail\":%u}}",
             g_door.open < 0 ? "unknown" : (g_door.open ? "open" : "closed"), (unsigned) g_door.door_s,
             g_batt_mv, echofi_battery_pct(g_batt_mv), g_last, g_err, (unsigned) xPortGetFreeHeapSize(), (unsigned) g_heap_min,
             ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(),
             Main_HasWiFiConnected() ? "true" : "false", cfgj,
             cred_has(ECHOFI_CERT_FILE, echofi_cred_pem) ? "true" : "false",
             cred_has(ECHOFI_KEY_FILE, echofi_cred_key) ? "true" : "false",
             g_test_state == 1 ? "running" : (g_test_state == 2 ? "done" : "idle"), g_test_text,
             g_auth ? g_auth->uid : "", g_owner, g_cloud_err,
             (unsigned) g_diag.wakes, (unsigned) g_diag.awake_s, (int) g_rebootReason,
             (unsigned) g_checks.n, (unsigned) g_checks.total_ms, (unsigned) g_checks.max_ms,
             (unsigned) g_checks.last_ms, (unsigned) g_checks.off, (unsigned) g_checks.fail);
    if (n < 0 || n >= STATE_MAX) json_reply(r, 500, "{}"); /* JSON cortado não serve */
    else json_reply(r, 200, j);
    free(j);
    return 0;
}

static int api_scan(http_request_t *r)
{
    char *j = malloc(1536);
    if (!j || scan_json("{", j, 1536) < 0) { free(j); return json_reply(r, 500, "{}"); }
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

static int echofi_http(http_request_t *r)
{
    const char *u = r->url; /* "echofi", "echofi/api/state", ... */
    g_touched = 1; /* página em uso: não dorme */
    if (!strncmp(u, "echofi/api/state", 16)) return api_state(r);
    if (!strncmp(u, "echofi/api/air/scan", 19)) return api_scan(r);
    if (r->method == HTTP_POST) {
        if (!strncmp(u, "echofi/api/config", 17)) {
            char body[512];
            int n = read_body(r, body, sizeof body);
            if (n <= 0) return json_reply(r, n == -413 ? 413 : 400, "{}");
            char owner[ECHOFI_UID_MAX];
            int has = echofi_owner_from_json(body, owner);
            int saved = has < 0 ? SETTINGS_EINVAL : settings_update(edit_json, body);
            if (saved == SETTINGS_EINVAL) return json_reply(r, 400, "{\"err\":\"ajuste inválido\"}");
            if (saved != SETTINGS_OK || (has && owner_set(owner) != 0))
                return json_reply(r, 500, "{\"err\":\"sem espaço na memória do sensor\"}");
            echofi_led_confirm(&g_led);
            return json_reply(r, 200, "{}");
        }
        if (!strncmp(u, "echofi/api/air/test", 19)) {
            echofi_settings_t set = settings_get();
            if (!set.ip[0] && !set.di[0]) return json_reply(r, 400, "{}");
            return json_reply(r, start_air_read(set.ip, set.port, set.di) == 0 ? 200 : 409, "{}");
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
#define BLE_NEXT_FILE "echofi_ble_next" /* o botão pediu o Bluetooth: abrir no próximo boot */
#define BLE_PASS_FILE "echofi_ble_pass" /* senha do Bluetooth; sem o arquivo vale a de fábrica */
static char g_wifi_ssid[33], g_wifi_pass[64]; /* guardado até o SAVE */
static int g_wifi_staged;

/* Pinos que existem no BK7231N e no BK7238, menos P10/P11 (a serial de gravação). */
#define PIN_MASK 0x15F3C3C3u /* 0,1,6-9,14-17,20-24,26,28 */
static const int DOOR_ROLES[] = {IOR_DoorSensorWithDeepSleep_NoPup, IOR_DoorSensorWithDeepSleep,
                                 IOR_DoorSensorWithDeepSleep_pd}; /* na ordem de echofi_pins_t.pull */

static int g_pull;            /* puxada atual dos pinos sem função: 0 = como o boot deixou, 1 cima, 2 baixo */
static int g_held_pin = -1;   /* pino sem função que a pessoa segurou para abrir o Bluetooth */

static echofi_pins_t pins_get(void)
{
    echofi_pins_t p = {-1, -1, 1};
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (p.btn < 0 && is_button(role)) p.btn = i;
        for (int k = 0; k < 3; k++)
            if (p.door < 0 && role == DOOR_ROLES[k]) { p.door = i; p.pull = k; }
    }
    return p;
}

static void pins_apply(const echofi_pins_t *p)
{
    echofi_pins_t old = pins_get();
    if (old.door == p->door && old.btn == p->btn && old.pull == p->pull) return;
    /* tira os papéis antigos (de todos os pinos) antes de pôr os novos: os dois podem trocar de lugar */
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i), door = 0;
        for (int k = 0; k < 3; k++) door |= role == DOOR_ROLES[k];
        if ((door && (i != p->door || role != DOOR_ROLES[p->pull])) || (is_button(role) && i != p->btn))
            PIN_SetPinRoleForPinIndex(i, IOR_None);
    }
    if (p->door >= 0) PIN_SetPinRoleForPinIndex(p->door, DOOR_ROLES[p->pull]);
    if (p->btn >= 0 && p->btn != old.btn) PIN_SetPinRoleForPinIndex(p->btn, IOR_Button);
    CFG_Save_SetupTimer();
    g_pull = 0;
    g_pin = -1;
    door_pin_setup();
}

/* Pinos sem função (os que o botão ou o ímã ainda não identificados podem usar). */
static uint32_t pins_free(void)
{
    uint32_t m = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++)
        if (((PIN_MASK >> i) & 1) && PIN_GetPinRoleForPinIndex(i) == IOR_None) m |= 1u << i;
#ifdef LED_PIN
    m &= ~(1u << LED_PIN); /* o LED não é botão nem ímã */
#endif
    return m;
}

static void pins_pull(int pull)
{
    if (g_pull == pull) return;
    uint32_t m = pins_free();
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        if (!((m >> i) & 1)) continue;
        if (pull == 2) HAL_PIN_Setup_Input_Pulldown(i);
        else HAL_PIN_Setup_Input_Pullup(i);
    }
    g_pull = pull;
    rtos_delay_milliseconds(10);
}

static uint32_t pins_level(void)
{
    uint32_t level = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++)
        if (((PIN_MASK >> i) & 1) && HAL_PIN_ReadDigitalInput(i)) level |= 1u << i;
    return level;
}

/* Níveis de todos os pinos: o app compara leituras enquanto a pessoa mexe no ímã ou no botão.
 * Os pinos sem função viram entrada com a puxada pedida (o reinício desfaz). */
static int ble_pins(void *ctx, int pull, char *out, size_t max)
{
    (void) ctx;
    pins_pull(pull);
    uint32_t level = pins_level();
    int n = snprintf(out, max, "{\"ok\":true,\"mask\":%u,\"level\":%u,\"pull\":%d}", (unsigned) PIN_MASK, (unsigned) level, pull);
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int ble_get_state(void *ctx, char *out, size_t max)
{
    (void) ctx;
    char cfgj[200], ssid[72], test[81];
    echofi_pins_t pins = pins_get();
    echofi_settings_t set = settings_get();
    echofi_settings_to_json(&set, cfgj, sizeof cfgj);
    snprintf(test, sizeof test, "%s", g_test_text);
    echofi_utf8_trim(test);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    int n = 0;
    for (int short_ = 0; short_ < 2; short_++) { /* não coube: vai sem o texto do teste */
    n = snprintf(out, max,
                     "{\"ok\":true,\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s,\"staged\":%s},\"cfg\":%s,"
                     "\"pins\":{\"door\":%d,\"btn\":%d,\"pull\":%d,\"level\":%d},"
                     "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},\"pass_default\":%s,\"heap\":%u,\"left\":%u,"
                     "\"battery_mv\":%d,\"battery_pct\":%d,\"cloud_id\":\"%s\",\"owner\":%s}",
                     ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(), Main_HasWiFiConnected() ? "true" : "false",
                     g_wifi_staged ? "true" : "false", cfgj, pins.door, pins.btn, pins.pull,
                     g_pin < 0 ? -1 : (HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0), cred_has(ECHOFI_CERT_FILE, echofi_cred_pem) ? "true" : "false",
                     cred_has(ECHOFI_KEY_FILE, echofi_cred_key) ? "true" : "false",
                     g_test_state == 1 ? "running" : (g_test_state == 2 ? "done" : "idle"), short_ ? "" : test,
                     file_exists(BLE_PASS_FILE) ? "false" : "true", (unsigned) xPortGetFreeHeapSize(), EchoFiBle_SecondsLeft(),
                     g_batt_mv, echofi_battery_pct(g_batt_mv),
                     g_auth ? g_auth->uid : "", g_owner[0] ? "true" : "false");
    if (n >= 0 && (size_t) n < max) break;
    }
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
    return echofi_storage_write(BLE_PASS_FILE, pass, (int) strlen(pass));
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
    echofi_pins_t pins = pins_get();
    char owner[ECHOFI_UID_MAX];
    int has = echofi_owner_from_json(json, owner);
    if (has < 0 || echofi_pins_from_json(&pins, json, PIN_MASK) != 0) return -1; /* confere tudo antes de mudar algo */
    /* o app não achou o botão, mas ele foi usado para abrir esta sessão */
    if (pins.btn < 0 && pins.door >= 0 && pins.door != g_held_pin) pins.btn = g_held_pin;
    if (settings_update(edit_json, json) != SETTINGS_OK) return -1;
    pins_apply(&pins);
    return has ? owner_set(owner) : 0;
}

static int ble_put_file(void *ctx, int slot, const uint8_t *data, size_t len)
{
    (void) ctx;
    init_lfs(1);
    if (!lfs_present()) return -1;
    lfs_mkdir(&lfs, "echofi"); /* já existir não é erro */
    return echofi_storage_write(slot == EFB_SLOT_PEM ? ECHOFI_CERT_FILE : ECHOFI_KEY_FILE, data, (int) len);
}

static int ble_scan(void *ctx, char *out, size_t max)
{
    (void) ctx;
    return scan_json("{\"ok\":true,", out, max);
}

static int ble_test(void *ctx)
{
    (void) ctx;
    echofi_settings_t set = settings_get();
    if (!set.ip[0] && !set.di[0]) return 2; /* escolha o ar antes */
    return start_air_read(set.ip, set.port, set.di) == 0 ? 0 : 1;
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
    echofi_led_confirm(&g_led);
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
                                      ble_get_pass, ble_set_pass, ble_random, ble_pins};

static void ble_start(void)
{
    int r = EchoFiBle_Start(&g_ble_host);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: Bluetooth %s",
                r == 0 ? "ligado" : (r == 1 ? "já estava ligado" : "não ligou (memória, ou já houve uma sessão neste boot: reinicie)"));
}

/* Aperto longo. A pilha só abre uma vez por boot: se já abriu, deixa um recado e reinicia. */
static void ble_from_button(void)
{
    if (!EchoFiBle_Used()) { ble_start(); return; }
    byte one = 1;
    if (echofi_storage_write(BLE_NEXT_FILE, &one, 1) != 0) return;
    g_btn_busy = 2;
    RESET_ScheduleModuleReset(1);
}

/* Segurar o botão ECHOFI_HOLD_S segundos liga o Bluetooth. Sem pino conhecido, vale qualquer pino
 * sem função que saia do repouso por esse tempo (o ímã ainda não configurado também conta). */
static void button_second(void)
{
    static echofi_hold_t hold;
    static int held;
    if (g_btn_busy == 2) return; /* reiniciando */
    g_btn_busy = 0;
    if (EchoFiBle_Active()) {
        memset(&hold, 0, sizeof hold);
        held = 0;
        return;
    }
    int down = button_pressed();
    if (down >= 0) {
        static int stale = -1;
        down = echofi_hold_filter(&stale, g_rebootReason == 4, down);
        held = down ? held + 1 : 0;
        g_btn_busy = down && held <= ECHOFI_HOLD_S; /* preso não segura o sensor acordado */
        if (held == ECHOFI_HOLD_S) ble_from_button();
        return;
    }
    pins_pull(1);
    uint32_t level = pins_level();
    int pin = echofi_hold_step(&hold, pins_free(), level);
    g_btn_busy = hold.pending;
    if (pin < 0) return;
    if (!((level >> pin) & 1)) { /* a função Button é "apertado = baixo" */
        g_held_pin = pin;
        echofi_pins_t p = pins_get();
        if (p.door >= 0) { /* o ímã já é conhecido, então este é o botão */
            p.btn = pin;
            pins_apply(&p);
        }
    }
    ble_from_button();
}

/* Abre o Bluetooth sozinho, uma vez por boot: ao pôr as pilhas ou depois de um reinício comum, só
 * se ainda falta configurar ou se o botão pediu. Sensor configurado abre apenas pelo botão.
 * Travamento e deep sleep (ímã, relógio) nunca abrem. Aos 8 s e não depois dos 30 s: se o Bluetooth
 * derrubar a placa, o OpenBeken conta boots curtos e, após alguns, sobe no modo de segurança. */
#define BLE_AUTO_S 8
static void ble_auto(void)
{
    static int s;
    if (s >= BLE_AUTO_S || ++s < BLE_AUTO_S) return;
    int missing = !CFG_GetWiFiSSID()[0] || !settings_get().di[0] || g_pin < 0 || !cred_has(ECHOFI_CERT_FILE, echofi_cred_pem) ||
                  !cred_has(ECHOFI_KEY_FILE, echofi_cred_key);
    int asked = file_exists(BLE_NEXT_FILE);
    if (asked) lfs_remove(&lfs, BLE_NEXT_FILE); /* vale para um boot só */
    if ((g_rebootReason == 0 || g_rebootReason == 1) && (missing || asked)) ble_start();
}

static commandResult_t CMD_Ble(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "stop")) EchoFiBle_Stop();
    else if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "resetpass")) {
        init_lfs(1);
        lfs_remove(&lfs, BLE_PASS_FILE); /* volta à senha de fábrica */
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: senha do Bluetooth voltou à de fábrica");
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
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: heap livre %u (mínimo visto %u)", (unsigned) xPortGetFreeHeapSize(),
                (unsigned) g_heap_min);
    return CMD_RES_OK;
}

/* LED azul do sensor de porta (acende em nível 0). Quando acende: ver echofi_led.h. No sono o
 * pino fica solto, o que também não acende. Não mexe se o pino for o do botão ou o do ímã.
 * Um timer de 100 ms: o passo de 1 s perderia um toque curto e não faria as piscadas. */
static beken_timer_t g_led_timer;

static void led_tick(void *arg)
{
    (void) arg;
#ifdef LED_PIN
    if (g_pin == LED_PIN || PIN_GetPinRoleForPinIndex(LED_PIN) == IOR_Button) return;
    if (PIN_GetPinRoleForPinIndex(LED_PIN) != IOR_None) PIN_SetPinRoleForPinIndex(LED_PIN, IOR_None);
    int config = 0;
#if ECHOFI_BLE
    config = EchoFiBle_Active();
#endif
    int on = echofi_led_step(&g_led, config, button_pressed() == 1, door_read());
    HAL_PIN_Setup_Output(LED_PIN);
    HAL_PIN_SetOutputValue(LED_PIN, !on);
#endif
}

static void led_init(void)
{
    /* 3 = acordou por um pino (ímã ou botão): a mudança já aconteceu, não há como vê-la nas leituras */
    if (g_rebootReason == 3) echofi_led_blink(&g_led);
    led_tick(NULL);
    if (rtos_init_timer(&g_led_timer, ECHOFI_LED_TICK_MS, led_tick, NULL) == kNoErr) rtos_start_timer(&g_led_timer);
}

/* Depois de ligar ou de salvar (nunca ao acordar do sono): uma piscada quando o Wi-Fi conectar. */
static void led_wifi_second(void)
{
    static int done;
    if (done || !Main_HasWiFiConnected()) return;
    done = 1;
    if (g_rebootReason == 0 || g_rebootReason == 1) echofi_led_confirm(&g_led);
}

void EchoFi_Init(void)
{
    g_set_lock = xSemaphoreCreateMutex();
    settings_load();
    if (g_rebootReason != 3 && g_rebootReason != 4) { /* não a cada despertar, para poupar a flash */
        shrink_file(CONFIG_FILE);
        shrink_file(ECHOFI_NAMES_FILE);
    }
    door_init();
    diag_load();
    battery_read(); /* depois de door_init, que diz qual pino é o do ímã */
    led_init();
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
    if (!g_sleeping) {
        ble_auto();
        button_second(); /* antes da porta: botão apertado segura o sono */
    }
#endif
    led_wifi_second();
    battery_second();
    door_second();
}

#endif
