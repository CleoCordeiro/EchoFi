/* Envio do estado e busca de ajustes no Firebase. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include <errno.h>
#include "../../littlefs/our_lfs.h"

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
static volatile int g_cloud_abort; /* o ar vai começar: o envio à nuvem desiste */
static int g_reconfigure; /* os ajustes mudaram: conferir de novo se há ar e chave */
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
static void fetch_step(void);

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

void ef_cloud_load(void)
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

int ef_cloud_owner_set(const char *uid)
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
    return ef_net_recv_timeout(&g_cloud_fd, buf, len, ms);
}

static void cloud_task(beken_thread_arg_t arg)
{
    (void) arg;
    static const echofi_net_t net = {NULL, cloud_open, cloud_close, cloud_send_io, cloud_recv_io, ef_millis, cloud_stop};
    int r = echofi_cloud_send(&net, g_auth, &g_event, &g_res, g_cloud_err, sizeof g_cloud_err);
    if (r != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: nuvem: %s", g_cloud_err);
    ef_heap_note();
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
                                .door_changed = door != g_sent[0], .battery_mv = ef_battery_mv(),
                                .battery_pct = echofi_battery_pct(ef_battery_mv()), .air = g_sent[1],
                                .wakes = ef_diag()->wakes, .awake_s = ef_diag()->awake_s, .reason = g_rebootReason,
                                .applied = g_applied.reported ? 0 : g_applied.version};
    return cloud_spawn();
}

/* Aplica os ajustes que vieram na resposta. 0 = nada a aplicar ou ainda não dá. */
static int remote_apply(void)
{
    uint32_t v = echofi_version_from_json(g_res.remote);
    if (!v || v == g_applied.version) return 0;
    int r = ef_settings_update(ef_edit_remote, g_res.remote);
    if (r != EF_SETTINGS_OK) {
        snprintf(g_cloud_err, sizeof g_cloud_err, r == EF_SETTINGS_EINVAL ? "ajuste inválido" : "sem espaço na memória do sensor");
        return 0;
    }
    g_applied.version = v;
    g_applied.reported = 0;
    applied_save();
    ef_led_confirm();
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
int ef_cloud_second(int raw, int door_open, int quiet_recheck)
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
    if (fresh && !ef_air_busy()) {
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
    if (!g_cloud_busy && quiet_recheck && raw == 1 && g_applied.reported) return 0;
    int what = raw * 4 + g_sent[1];
    if (what != seen) { /* novidade (porta ou desligamento): tenta outra vez */
        seen = what;
        waited = gave_up = 0;
    }
    int pending = g_sent[1] || !g_applied.reported || (raw >= 0 && raw != g_sent[0]);
    if (g_cloud_busy) return 1;
    if (!pending) { waited = gave_up = 0; return 0; }
    if (ef_air_busy()) return 1; /* conversa com o ar: não conta como espera */
    if (gave_up || ++waited > CLOUD_HOLD_S) return 0;
    /* só com a leitura confirmada, e nunca durante uma conversa com o ar */
    if (Main_HasWiFiConnected() && door_open >= 0 && door_open == raw && cloud_start(raw) != 0)
        gave_up = 1;
    return 1;
}

void ef_cloud_abort(void) { g_cloud_abort = 1; }
const char *ef_cloud_uid(void) { return g_auth ? g_auth->uid : ""; }
const char *ef_cloud_owner(void) { return g_owner; }
const char *ef_cloud_error(void) { return g_cloud_err; }

/* desligamento (1) ou falha (2) que vai junto no próximo envio */
void ef_cloud_report_off(int news)
{
    g_sent[1] = (uint8_t) news;
    sent_save();
}

void ef_cloud_fetch_request(void)
{
    if (g_owner[0]) {
        g_fetch = 1;
        fetch_step();
    } else {
        g_fetched = 1; /* sem conta: vale a automação gravada */
    }
}

void ef_cloud_fetch_cancel(void) { g_fetch = g_fetched = 0; }

int ef_cloud_take_fetched(void)
{
    int fetched = g_fetched;
    g_fetched = 0;
    return fetched;
}

int ef_cloud_take_reconfigure(void)
{
    int reconfigure = g_reconfigure;
    g_reconfigure = 0;
    return reconfigure;
}

#endif
