/* Sends the state and fetches settings on Firebase. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include <errno.h>
#include "../../littlefs/our_lfs.h"

/* ---- cloud (Firebase) ----
 * The EchoFiCloud task only uses the network; flash is read and written in the one-second thread. */
#define OWNER_FILE "echofi_owner" /* uid of who may read; without the file nothing is sent */
#define AUTH_FILE "echofi_auth"   /* echofi_auth_t: the sensor identity */
#define SENT_FILE "echofi_sent"   /* {door already sent (255 = none), pending turn-off} */
#define CLOUD_HOLD_S 30           /* at most this long awake, per change, waiting to upload */
#define CONNECT_MS 5000

static char g_owner[ECHOFI_UID_MAX];
static echofi_auth_t *g_auth;
/* What the database already has; the two bytes are the content of SENT_FILE. */
#define DOOR_NOT_SENT 255
static struct { uint8_t door, off; } g_sent = {DOOR_NOT_SENT, 0}; /* off: ef_cloud_report_off, still to send */
static volatile int g_cloud_abort; /* the air conditioner is about to start: the upload to the cloud gives up */
static int g_reconfigure; /* the settings changed: check again whether there is an air conditioner and a key */
static volatile int g_cloud_busy;
static volatile enum { CLOUD_FAILED = -1, CLOUD_RUNNING = 0, CLOUD_OK = 1 } g_cloud_done;
static echofi_cloud_res_t g_res;
/* Settings from Firebase: applied version and whether the database already knows. Without the file, nothing applied. */
#define APPLIED_FILE "echofi_ajustes"
static struct { uint32_t version, reported; } g_applied = {0, 1};
static echofi_event_t g_event;
static char g_event_ip[16], g_event_owner[ECHOFI_UID_MAX], g_cloud_err[48];
static int g_cloud_fd = -1;
/* fetch of the settings before turning off */
static enum { FETCH_NONE, FETCH_REQUESTED, FETCH_RUNNING } g_fetch;
static int g_fetched; /* finished: tell the door rule */

static int auth_ready(void);
static void fetch_step(void);

static void sent_save(void)
{
    if (echofi_storage_write(SENT_FILE, &g_sent, sizeof g_sent) != 0)
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: could not write %s", SENT_FILE);
}
static void applied_save(void)
{
    if (echofi_storage_write(APPLIED_FILE, &g_applied, sizeof g_applied) != 0)
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: could not write %s", APPLIED_FILE);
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
    if (echofi_storage_read_exact(SENT_FILE, &g_sent, sizeof g_sent) == 0 && g_sent.off > EF_OFF_FAILED)
        g_sent.off = EF_OFF_NONE;
}

/* The identity is three lines: uid, refresh token and id token. */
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
        snprintf(g_cloud_err, sizeof g_cloud_err, EF_ERR_NO_SPACE);
    free(b);
}

int ef_cloud_owner_set(const char *uid)
{
    if (!strcmp(uid, g_owner)) return 0;
    if (echofi_storage_write(OWNER_FILE, uid, (int) strlen(uid)) != 0) {
        snprintf(g_cloud_err, sizeof g_cloud_err, EF_ERR_NO_SPACE);
        return -1;
    }
    snprintf(g_owner, sizeof g_owner, "%s", uid);
    g_sent.door = DOOR_NOT_SENT; /* new owner: send the current state */
    sent_save();
    g_applied.version = 0; /* and their settings apply, whatever the version */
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

/* DNS and TCP on port 443, without exceeding CONNECT_MS on connect. */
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
    if (r != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: cloud: %s", g_cloud_err);
    ef_heap_note();
    g_cloud_done = r == 0 ? CLOUD_OK : CLOUD_FAILED;
    rtos_delete_thread(NULL);
}

/* Runs g_event in the network task. */
static int cloud_spawn(void)
{
    g_cloud_abort = 0;
    g_cloud_done = CLOUD_RUNNING;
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
                                .door_changed = door != g_sent.door, .battery_mv = ef_battery_mv(),
                                .battery_pct = echofi_battery_pct(ef_battery_mv()), .air = g_sent.off,
                                .wakes = ef_diag()->wakes, .awake_s = ef_diag()->awake_s, .reason = g_rebootReason,
                                .applied = g_applied.reported ? 0 : g_applied.version};
    return cloud_spawn();
}

/* Applies the settings that came in the response. 0 = nothing to apply or not possible yet. */
static int remote_apply(void)
{
    uint32_t v = echofi_version_from_json(g_res.remote);
    if (!v || v == g_applied.version) return 0;
    int r = ef_settings_update(ef_edit_remote, g_res.remote);
    if (r != EF_SETTINGS_OK) {
        snprintf(g_cloud_err, sizeof g_cloud_err, r == EF_SETTINGS_EINVAL ? "ajuste inválido" : EF_ERR_NO_SPACE);
        return 0;
    }
    g_applied.version = v;
    g_applied.reported = 0;
    applied_save();
    ef_led_confirm();
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: settings %u applied", (unsigned) v);
    return 1;
}

/* Starts the requested fetch, as soon as the cloud network is free. */
static void fetch_step(void)
{
    if (g_fetch != FETCH_REQUESTED || g_cloud_busy) return;
    g_event = (echofi_event_t) {.fetch_only = 1};
    snprintf(g_event_owner, sizeof g_event_owner, "%s", g_owner);
    if (auth_ready() && cloud_spawn() == 0) g_fetch = FETCH_RUNNING;
    else { g_fetch = FETCH_NONE; g_fetched = 1; }
}

/* One step per second. Returns 1 while it is worth staying awake for the cloud. Failed: gives up
 * until the door changes again or the sensor wakes up again (stays pending). */
int ef_cloud_second(int raw, int door_open, int quiet_recheck)
{
    static int waited, gave_up, fresh, seen = -100;
    if (g_cloud_done != CLOUD_RUNNING) {
        if (g_res.auth_changed) auth_save();
        if (g_event.fetch_only) { /* doesn't touch what is pending upload */
            if (g_cloud_done == CLOUD_OK) fresh = 1;
            if (g_fetch == FETCH_RUNNING) { g_fetch = FETCH_NONE; g_fetched = 1; }
        } else if (g_cloud_done == CLOUD_OK) {
            if (g_event.door >= 0) g_sent.door = (uint8_t) g_event.door;
            if (g_sent.off == g_event.air) g_sent.off = 0;
            if (strcmp(g_event_owner, g_owner)) g_sent.door = DOOR_NOT_SENT;
            sent_save();
            if (g_res.reported && g_event.applied == g_applied.version) {
                g_applied.reported = 1;
                applied_save();
            } else if (g_event.applied && !g_sent.off && g_sent.door == raw) {
                gave_up = 1; /* only the confirmation didn't get in: try on the next wake-up */
            }
            fresh = 1;
        } else if (!g_cloud_abort) {
            gave_up = 1;
        }
        g_cloud_done = CLOUD_RUNNING;
        g_cloud_busy = 0;
    }
    /* during a conversation with the air conditioner the settings wait: it uses the ones in effect when it started */
    if (fresh && !ef_air_busy()) {
        fresh = 0;
        if (g_owner[0] && !strcmp(g_event_owner, g_owner) && remote_apply()) {
            waited = gave_up = 0;
            g_reconfigure = 1;
        }
    }
    fetch_step();
    /* don't start an upload that the turn-off, right after, would cut */
    if (g_fetch || g_fetched) return 1;
    if (!g_owner[0]) return g_cloud_busy;
    /* periodic check with nothing new: nothing goes to the cloud. An old pending item only every 1 h. */
    if (!g_cloud_busy && quiet_recheck && raw == 1 && g_applied.reported) return 0;
    int what = raw * 4 + g_sent.off;
    if (what != seen) { /* something new (door or turn-off): try again */
        seen = what;
        waited = gave_up = 0;
    }
    int pending = g_sent.off || !g_applied.reported || (raw >= 0 && raw != g_sent.door);
    if (g_cloud_busy) return 1;
    if (!pending) { waited = gave_up = 0; return 0; }
    if (ef_air_busy()) return 1; /* conversation with the air conditioner: doesn't count as waiting */
    if (gave_up || ++waited > CLOUD_HOLD_S) return 0;
    /* only with a confirmed reading, and never during a conversation with the air conditioner */
    if (Main_HasWiFiConnected() && door_open >= 0 && door_open == raw && cloud_start(raw) != 0)
        gave_up = 1;
    return 1;
}

void ef_cloud_abort(void) { g_cloud_abort = 1; }
const char *ef_cloud_uid(void) { return g_auth ? g_auth->uid : ""; }
const char *ef_cloud_owner(void) { return g_owner; }
const char *ef_cloud_error(void) { return g_cloud_err; }

/* turn-off or failure (EF_OFF_*) that goes with the next upload */
void ef_cloud_report_off(int news)
{
    g_sent.off = (uint8_t) news;
    sent_save();
}

void ef_cloud_fetch_request(void)
{
    if (g_owner[0]) {
        g_fetch = FETCH_REQUESTED;
        fetch_step();
    } else {
        g_fetched = 1; /* no account: the stored automation applies */
    }
}

void ef_cloud_fetch_cancel(void) { g_fetch = FETCH_NONE, g_fetched = 0; }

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
