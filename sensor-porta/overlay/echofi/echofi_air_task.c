/* Conversations with the air conditioner (test and turn-off), each in its own task. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "../../littlefs/our_lfs.h"

static char g_test_text[112];
static volatile enum { TEST_IDLE, TEST_RUNNING, TEST_DONE } g_test_state;
static volatile int g_busy;
static char g_last[40];
static volatile int g_air_result = ECHOFI_AIR_NONE;
static volatile int g_new_ip; /* g_found has the air conditioner at another address */
static volatile int g_air_sent; /* the last conversation sent the turn-off command */
static int g_periodic; /* the current request is a periodic check */

static void air_log(const char *m, int code)
{
    ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: %s failed -0x%04x", m, (unsigned) -code);
}

/* ---- air conditioner reading (own task: large stack) ---- */
/* The current request. Only whoever got the turn in air_claim() writes here and in g_air. */
static struct {
    char ip[16];
    int port;
    char di[37];
} g_req;
/* new address of the air conditioner, found by the turn-off search */
static struct {
    char ip[16];
    int port;
    char di[37];
} g_found;

/* One conversation with the air conditioner at a time: test and set with no other task in between.
 * 1 = it's your turn. */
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

/* Conversation with the air conditioner: one at a time (g_busy). Large, so kept off the stack. */
static echofi_air_t g_air;
static int g_air_fd = -1;

static void sleep_ms_(uint32_t ms) { rtos_delay_milliseconds(ms); }

/* Step that failed in the last conversation, for the state and the test text (survives sleep). */
#define ERR_FILE "echofi_err"
static char g_err[48];

static void err_set(const char *step, int code)
{
    if (!step) g_err[0] = 0;
    else if (code < 0)
        snprintf(g_err, sizeof g_err, "%s -0x%04x, heap %u", step, (unsigned) -code, (unsigned) xPortGetFreeHeapSize());
    else snprintf(g_err, sizeof g_err, "%s %d, heap %u", step, code, (unsigned) xPortGetFreeHeapSize());
}

static void err_save(void)
{
    if (g_err[0]) {
        if (echofi_storage_write(ERR_FILE, g_err, (int) strlen(g_err)) != 0)
            ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: could not write %s", ERR_FILE);
    } else if (ef_file_exists(ERR_FILE)) lfs_remove(&lfs, ERR_FILE);
}

static void air_close_socket(void)
{
    close(g_air_fd);
    g_air_fd = -1;
}

/* Handshake with g_req.ip:port. 0 = ok, -1 = socket, -2 = DTLS (see g_air.step and g_air.code). */
static int air_connect(const char *cert, const char *key)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(g_req.port)};
    a.sin_addr.s_addr = inet_addr(g_req.ip);
    g_air.step = "socket UDP";
    g_air.code = 0;
    g_air_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (g_air_fd < 0) return -1;
    if (connect(g_air_fd, (struct sockaddr *) &a, sizeof a) == 0) {
        static echofi_air_cfg_t cfg; /* g_air keeps the pointer after this function returns */
        cfg = (echofi_air_cfg_t){.io_ctx = &g_air_fd,
                                 .io_send = ef_net_send,
                                 .io_recv = ef_net_recv,
                                 .io_recv_timeout = ef_net_recv_timeout,
                                 .millis = ef_millis,
                                 .cert_pem = cert,
                                 .key_pem = key,
                                 .log = air_log,
                                 .sleep_ms = sleep_ms_};
        if (echofi_air_open(&g_air, &cfg) == 0) return 0;
        air_close_socket();
        return -2;
    }
    air_close_socket();
    return -1;
}

static void air_disconnect(void)
{
    echofi_air_close(&g_air);
    air_close_socket();
}

/* Finds the air conditioner by di and puts its address in g_req. 0 = found. */
static int air_find(void)
{
    echofi_found_t f;
    if (!ef_discover(&f, 1, g_req.di)) return -1;
    strcpy(g_req.ip, f.ip);
    g_req.port = f.port;
    return 0;
}

/* Handshake, read the identity and the power state; leaves the result in the test text. */
static void air_read(const char *cert, const char *key, size_t h0)
{
    if (!g_req.ip[0] && (air_find() != 0 || !g_req.ip[0])) { /* no stored IP: find it by di */
        test_set("ar com esse di não apareceu na rede");
        return;
    }
    uint32_t t0 = ef_millis();
    int e = air_connect(cert, key);
    if (e != 0) {
        err_set(g_air.step, g_air.code);
        if (e == -2) test_set("handshake DTLS falhou: %s", g_err);
        else test_set("socket UDP para %s:%d falhou", g_req.ip, g_req.port);
        return;
    }
    ef_heap_note();
    size_t h1 = xPortGetFreeHeapSize();
    char di[37] = "", name[48] = "";
    int info = echofi_air_read_info(&g_air, di, name, sizeof name);
    int p = echofi_air_read_power(&g_air);
    if (info != 0 || p < 0) err_set(g_air.step, g_air.code);
    else err_set(NULL, 0);
    air_disconnect();
    int match = info == 0 && (g_req.di[0] == 0 || !strcmp(di, g_req.di));
    test_set("handshake %u ms · %s · %s", (unsigned) (ef_millis() - t0),
             info != 0 ? "/oic/d falhou" : (match ? "di confere" : "ATENÇÃO: di diferente, é outro ar"),
             p < 0 ? g_err : (p ? "ar ligado" : "ar desligado"));
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: %s; free heap %u -> %u (DTLS uses %u)", g_test_text, (unsigned) h0,
                (unsigned) h1, (unsigned) (h0 - h1));
}

static void air_read_task(beken_thread_arg_t arg)
{
    (void) arg;
    size_t h0 = xPortGetFreeHeapSize();
    byte *cert = ef_cert_read();
    byte *key = ef_key_read();
    if (!cert || !key) test_set("faltam client.pem e client.key");
    else air_read((const char *) cert, (const char *) key, h0);
    free(cert);
    free(key);
    err_save();
    ef_heap_note();
    g_test_state = TEST_DONE;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

int ef_air_start_read(const char *ip, int port, const char *di)
{
    if (!air_claim()) return -1;
    snprintf(g_req.ip, sizeof g_req.ip, "%s", ip);
    snprintf(g_req.di, sizeof g_req.di, "%s", di);
    g_req.port = port;
    g_test_state = TEST_RUNNING;
    g_test_text[0] = 0;
    if (ef_task_start("EchoFiAir", (beken_thread_function_t) air_read_task) != 0) {
        g_busy = 0;
        g_test_state = TEST_IDLE;
        return -1;
    }
    return 0;
}

static void last_set(const char *t)
{
    strncpy(g_last, t, sizeof g_last - 1); /* fixed texts only: they go raw into the JSON */
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: %s", t);
}

/* Turns off the configured air conditioner. Tries the stored address and, if that fails, searches
 * by di. Only sends the command to the device whose di is exactly the configured one, and a single
 * POST per call: repeating is the rule's decision (retry_s, max_tries). Without confirmation,
 * reconnects and only READS the state. No new attempt starts after AIR_DEADLINE_MS (the rule waits
 * ECHOFI_AIR_MAX_S). */
#define AIR_TRIES 2 /* handshakes per address, and reconnections to confirm */
#define AIR_DEADLINE_MS 90000
#define AIR_RETRY_MS 2000

/* Connects and checks the di. 1 = it is the configured unit (stays connected), 0 = another one, -1 = failed. */
static int air_open_ours(const char *cert, const char *key)
{
    if (air_connect(cert, key) != 0) {
        err_set(g_air.step, g_air.code);
        return -1;
    }
    ef_heap_note();
    char di[37] = "", name[48] = "";
    if (echofi_air_read_info(&g_air, di, name, sizeof name) != 0) {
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

/* Sends the command on the open conversation with our unit. 0 = confirmed off. */
static int air_send_off(void)
{
    int r = echofi_air_turn_off(&g_air);
    if (r != 0) err_set(g_air.step, g_air.code);
    g_air_sent = g_air.sent;
    air_disconnect();
    return r;
}

/* One command: tries the stored address and, if that fails, searches by di. *ours = the configured
 * unit was reached. 0 = confirmed off. */
static int air_try_off(const char *cert, const char *key, uint32_t t0, int *ours)
{
    for (int search = g_req.ip[0] ? 0 : 1; search < 2 && !*ours; search++) {
        if (search && air_find() != 0) break;
        /* on a periodic check, one handshake per address: the next one comes in 10 min */
        for (int t = 0; t < (g_periodic ? 1 : AIR_TRIES) && ef_millis() - t0 < AIR_DEADLINE_MS; t++) {
            if (t) rtos_delay_milliseconds(AIR_RETRY_MS);
            int o = air_open_ours(cert, key);
            if (o < 0) continue;
            if (o == 0) break; /* another unit at this address */
            *ours = 1;
            if (search) {
                strcpy(g_found.ip, g_req.ip);
                strcpy(g_found.di, g_req.di);
                g_found.port = g_req.port;
                g_new_ip = 1;
            }
            return air_send_off();
        }
    }
    return -1;
}

/* Found the unit but not confirmed: new conversation, read only. 0 = it is off. */
static int air_confirm_off(const char *cert, const char *key, uint32_t t0)
{
    for (int t = 0; t < AIR_TRIES && ef_millis() - t0 < AIR_DEADLINE_MS; t++) {
        rtos_delay_milliseconds(AIR_RETRY_MS);
        if (air_open_ours(cert, key) != 1) continue;
        int p = echofi_air_read_power(&g_air);
        if (p < 0) err_set(g_air.step, g_air.code);
        else if (p != 0) err_set("ar continua ligado", 0);
        air_disconnect();
        if (p == 0) return 0;
    }
    return -1;
}

static void air_off_task(beken_thread_arg_t arg)
{
    (void) arg;
    int result = ECHOFI_AIR_FAIL, ours = 0;
    uint32_t t0 = ef_millis();
    byte *cert = ef_cert_read();
    byte *key = ef_key_read();
    if (!cert || !key) {
        err_set("sem certificado", 0);
    } else {
        const char *c = (const char *) cert, *k = (const char *) key;
        err_set("ar nao achado na rede", 0);
        if (air_try_off(c, k, t0, &ours) == 0 || (ours && air_confirm_off(c, k, t0) == 0)) result = ECHOFI_AIR_OK;
    }
    free(cert);
    free(key);
    if (result == ECHOFI_AIR_OK) err_set(NULL, 0);
    else ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: turning the air conditioner off: %s", g_err);
    err_save();
    ef_heap_note();
    last_set(result != ECHOFI_AIR_OK ? "não consegui desligar o ar"
             : g_air_sent            ? "porta aberta: ar desligado"
                                     : "porta aberta: ar já estava desligado");
    g_air_result = result;
    g_busy = 0;
    rtos_delete_thread(NULL);
}

void ef_air_start_off(int periodic)
{
    g_periodic = periodic;
    g_air_sent = 0;
    if (!air_claim()) { /* a test has just started: the rule tries again */
        g_air_result = ECHOFI_AIR_FAIL;
        return;
    }
    echofi_settings_t set = ef_settings_get();
    strcpy(g_req.ip, set.ip);
    strcpy(g_req.di, set.di);
    g_req.port = set.port;
    g_new_ip = 0;
    ef_cloud_abort(); /* the air conditioner has priority: the upload in progress gives up and is redone later */
    if (ef_task_start("EchoFiOff", (beken_thread_function_t) air_off_task) != 0) {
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
const char *ef_air_test_state(void)
{
    return g_test_state == TEST_RUNNING ? "running" : (g_test_state == TEST_DONE ? "done" : "idle");
}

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

/* the air conditioner changed address: store it, if it is still the same unit */
void ef_air_save_new_address(void)
{
    if (!g_new_ip) return;
    g_new_ip = 0;
    ef_settings_update(edit_address, NULL);
}

#endif
