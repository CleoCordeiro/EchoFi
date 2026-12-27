/* Conversas com o ar (teste e desligamento), cada uma em tarefa própria. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "../../littlefs/our_lfs.h"

static char g_test_text[112];
static volatile int g_test_state; /* 0 parado, 1 rodando, 2 pronto */
static volatile int g_busy;
static char g_last[40];
static volatile int g_air_result = ECHOFI_AIR_NONE;
static volatile int g_new_ip; /* g_found tem o ar em outro endereço */
static volatile int g_air_sent; /* a última conversa mandou o comando de desligar */
static int g_periodic;          /* o pedido em curso é uma conferência periódica */

static void air_log(const char *m, int code)
{
    ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: %s falhou -0x%04x", m, (unsigned) -code);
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
    } else if (ef_file_exists(ERR_FILE)) lfs_remove(&lfs, ERR_FILE);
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
        cfg = (echofi_air_cfg_t) {.io_ctx = &g_air_fd, .io_send = ef_net_send, .io_recv = ef_net_recv,
                                  .io_recv_timeout = ef_net_recv_timeout, .millis = ef_millis,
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
    byte *cert = ef_cert_read();
    byte *key = ef_key_read();
    if (!cert || !key) {
        test_set("faltam client.pem e client.key");
        goto out;
    }
    if (!g_req.ip[0]) { /* sem IP guardado: acha pelo di */
        echofi_found_t f;
        if (ef_discover(&f, 1, g_req.di)) { strcpy(g_req.ip, f.ip); g_req.port = f.port; }
        if (!g_req.ip[0]) { test_set("ar com esse di não apareceu na rede"); goto out; }
    }
    uint32_t t0 = ef_millis();
    int e = air_connect((const char *) cert, (const char *) key);
    if (e != 0) {
        err_set(g_air.step, g_air.code);
        if (e == -2) test_set("handshake DTLS falhou: %s", g_err);
        else test_set("socket UDP para %s:%d falhou", g_req.ip, g_req.port);
        goto out;
    }
    ef_heap_note();
    size_t h1 = xPortGetFreeHeapSize();
    char di[37] = "", nome[48] = "";
    int info = echofi_air_read_info(&g_air, di, nome, sizeof nome);
    int p = echofi_air_read_power(&g_air);
    if (info != 0 || p < 0) err_set(g_air.step, g_air.code);
    else err_set(NULL, 0);
    air_disconnect();
    int match = info == 0 && (g_req.di[0] == 0 || !strcmp(di, g_req.di));
    test_set("handshake %u ms · %s · %s", (unsigned) (ef_millis() - t0),
             info != 0 ? "/oic/d falhou" : (match ? "di confere" : "ATENÇÃO: di diferente, é outro ar"),
             p < 0 ? g_err : (p ? "ar ligado" : "ar desligado"));
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: %s; heap livre %u -> %u (DTLS usa %u)", g_test_text,
                (unsigned) h0, (unsigned) h1, (unsigned) (h0 - h1));
out:
    free(cert);
    free(key);
    err_save();
    ef_heap_note();
    g_test_state = 2;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

int ef_air_start_read(const char *ip, int port, const char *di)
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
    ef_heap_note();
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
    uint32_t t0 = ef_millis();
    byte *cert = ef_cert_read();
    byte *key = ef_key_read();
    if (!cert || !key) err_set("sem certificado", 0);
    else err_set("ar nao achado na rede", 0);
    for (int k = g_req.ip[0] ? 0 : 1; cert && key && k < 2 && !ours; k++) {
        if (k == 1) {
            echofi_found_t f;
            if (!ef_discover(&f, 1, g_req.di)) break;
            strcpy(g_req.ip, f.ip);
            g_req.port = f.port;
        }
        /* na conferência periódica, um handshake por endereço: a próxima vem em 10 min */
        for (int t = 0; t < (g_periodic ? 1 : AIR_TRIES) && ef_millis() - t0 < AIR_DEADLINE_MS; t++) {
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
    for (int t = 0; ours && result != ECHOFI_AIR_OK && t < AIR_TRIES && ef_millis() - t0 < AIR_DEADLINE_MS; t++) {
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
    ef_heap_note();
    last_set(result != ECHOFI_AIR_OK ? "não consegui desligar o ar"
             : g_air_sent ? "porta aberta: ar desligado" : "porta aberta: ar já estava desligado");
    g_air_result = result;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

void ef_air_start_off(int periodic)
{
    g_periodic = periodic;
    g_air_sent = 0;
    if (!air_claim()) { /* um teste acabou de começar: a regra tenta de novo */
        g_air_result = ECHOFI_AIR_FAIL;
        return;
    }
    echofi_settings_t set = ef_settings_get();
    strcpy(g_req.ip, set.ip);
    strcpy(g_req.di, set.di);
    g_req.port = set.port;
    g_new_ip = 0;
    ef_cloud_abort(); /* o ar tem prioridade: o envio em curso desiste e é refeito depois */
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiOff",
                           (beken_thread_function_t) air_off_task, 8192, 0) != kNoErr) {
        g_air_result = ECHOFI_AIR_FAIL;
        g_busy = 0;
    }
}

static int edit_address(echofi_settings_t *s, const void *ctx)
{
    (void) ctx;
    if (strcmp(s->di, g_found.di)) return 1;
    strcpy(s->ip, g_found.ip);
    s->port = (uint16_t) g_found.port;
    return 0;
}

int ef_air_busy(void) { return g_busy; }
int ef_air_sent(void) { return g_air_sent; }
int ef_air_periodic(void) { return g_periodic; }
const char *ef_air_last(void) { return g_last; }
const char *ef_air_error(void) { return g_err; }
const char *ef_air_test_text(void) { return g_test_text; }
const char *ef_air_test_state(void) { return g_test_state == 1 ? "running" : (g_test_state == 2 ? "done" : "idle"); }

void ef_air_error_load(void)
{
    byte *b = LFS_ReadFile(ERR_FILE);
    if (b) {
        snprintf(g_err, sizeof g_err, "%s", (const char *) b);
        free(b);
    }
}

int ef_air_take_result(void)
{
    int result = g_air_result;
    if (result != ECHOFI_AIR_NONE) g_air_result = ECHOFI_AIR_NONE;
    return result;
}

/* o ar mudou de endereço: guarda, se ainda é o mesmo ar */
void ef_air_save_new_address(void)
{
    if (!g_new_ip) return;
    g_new_ip = 0;
    ef_settings_update(edit_address, NULL);
}

#endif
