/* Sends the state and fetches settings on Firebase. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include <errno.h>
#include "echofi_cloud_cfg.h"
#include "echofi_fw.h"
#include "echofi_version.h"
#include "../../littlefs/our_lfs.h"

/* ---- cloud (Firebase) ----
 * The EchoFiCloud task only uses the network; flash is read and written in the one-second thread. */
#define OWNER_FILE "echofi_owner" /* uid of who may read; without the file nothing is sent */
#define AUTH_FILE "echofi_auth" /* echofi_auth_t: the sensor identity */
#define SENT_FILE "echofi_sent" /* {door already sent (255 = none), pending turn-off} */
#define CONNECT_MS 5000

static char g_owner[ECHOFI_UID_MAX];
static echofi_auth_t *g_auth;
/* What the database already has; the two bytes are the content of SENT_FILE. */
#define DOOR_NOT_SENT 255
static struct {
    uint8_t door, off;
} g_sent = {DOOR_NOT_SENT, 0}; /* off: ef_cloud_report_off, still to send */
static volatile int g_cloud_abort; /* the air conditioner is about to start: the upload to the cloud gives up */
static int g_reconfigure; /* the settings changed: check again whether there is an air conditioner and a key */
static volatile int g_cloud_busy;
static volatile enum { CLOUD_FAILED = -1, CLOUD_RUNNING = 0, CLOUD_OK = 1 } g_cloud_done;
static echofi_cloud_res_t g_res;
/* Settings from Firebase: applied version and whether the database already knows. Without the file, nothing applied. */
#define APPLIED_FILE "echofi_ajustes"
static struct {
    uint32_t version, reported;
} g_applied = {0, 1};
static echofi_event_t g_event;
static char g_event_ip[16], g_event_owner[ECHOFI_UID_MAX], g_cloud_err[48];
static int g_cloud_fd = -1;
/* fetch of the settings before turning off */
static enum { FETCH_NONE, FETCH_REQUESTED, FETCH_RUNNING } g_fetch;
static int g_fetched; /* finished: tell the door rule */

static echofi_sync_t g_sync = ECHOFI_SYNC_INIT;

/* update asked by the app (echofi_update.h) */
#define UPDATE_FILE "echofi_update"
static echofi_update_t g_upd;
static int g_check_due; /* talk to the cloud even with nothing new */
static int g_upd_tried; /* one try per wake-up */
static volatile int g_download; /* the cloud task is updating */
static volatile int g_door_abort;
static volatile int g_dl_why; /* 0 = applied; echofi_fw_err or ECHOFI_UPD_NET */
static uint32_t g_dl_deadline;

/* echofi_ota_hal.inc */
extern int echofi_ota_begin(uint32_t total, uint32_t version);
extern void echofi_ota_data(const uint8_t *d, uint32_t n);
extern int echofi_ota_end(void);

static void update_save(void)
{
    if (echofi_storage_write(UPDATE_FILE, &g_upd, sizeof g_upd) != 0)
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: could not write %s", UPDATE_FILE);
}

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
    echofi_storage_read_exact(UPDATE_FILE, &g_upd, sizeof g_upd);
    g_check_due = g_owner[0] != 0;
    if (g_upd.id && g_upd.version <= ECHOFI_FW_VERSION) { /* the new version booted: done */
        memset(&g_upd, 0, sizeof g_upd);
        update_save();
    }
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
    if (echofi_storage_write(AUTH_FILE, b, n) != 0) snprintf(g_cloud_err, sizeof g_cloud_err, EF_ERR_NO_SPACE);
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

static int cloud_stop(void *ctx)
{
    (void) ctx;
    return g_cloud_abort || (g_download && (int32_t) (ef_millis() - g_dl_deadline) > 0);
}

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
    if (!ok) {
        cloud_close(ctx);
        return -1;
    }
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

static int dl_begin(void *ctx, uint32_t total)
{
    *(int *) ctx = echofi_ota_begin(total, g_upd.version) == 0;
    return *(int *) ctx ? 0 : -1;
}

static int dl_data(void *ctx, const uint8_t *d, uint32_t n)
{
    (void) ctx;
    echofi_ota_data(d, n);
    return 0;
}

/* Downloads and checks the file; the header is only written if everything matches. */
static int download(const echofi_net_t *net)
{
    char path[48], err[48];
    int open = 0;
    const echofi_sink_t sink = {&open, dl_begin, dl_data};
    snprintf(path, sizeof path, ECHOFI_FB_FW_PATH, (unsigned) g_upd.version);
    int got = echofi_cloud_download(net, ECHOFI_FB_FW_HOST, path, &sink, err, sizeof err);
    if (got != 0) snprintf(g_cloud_err, sizeof g_cloud_err, "%s", err);
    if (!open) return ECHOFI_UPD_NET;
    int why = echofi_ota_end(); /* also after a cut download: ends it without applying */
    return got != 0 ? ECHOFI_UPD_NET : why;
}

static void cloud_task(beken_thread_arg_t arg)
{
    (void) arg;
    static const echofi_net_t net = {NULL,          cloud_open, cloud_close, cloud_send_io,
                                     cloud_recv_io, ef_millis,  cloud_stop};
    int r = echofi_cloud_send(&net, g_auth, &g_event, &g_res, g_cloud_err, sizeof g_cloud_err);
    if (r != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: cloud: %s", g_cloud_err);
    if (g_download) g_dl_why = r == 0 ? download(&net) : ECHOFI_UPD_NET;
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
    if (ef_task_start("EchoFiCloud", (beken_thread_function_t) cloud_task) != 0) {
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
    g_event = (echofi_event_t){.owner = g_event_owner,
                               .ip = g_event_ip,
                               .door = door,
                               .door_changed = door != g_sent.door,
                               .battery_mv = ef_battery_mv(),
                               .battery_pct = echofi_battery_pct(ef_battery_mv()),
                               .air = g_sent.off,
                               .wakes = ef_diag()->wakes,
                               .awake_s = ef_diag()->awake_s,
                               .reason = g_rebootReason,
                               .applied = g_applied.reported ? 0 : g_applied.version,
                               .fw = ECHOFI_FW_VERSION,
                               .fw_req = g_upd.id,
                               .fw_state = echofi_update_state(&g_upd),
                               .fw_err = !g_upd.why ? ""
                                         : g_upd.why == ECHOFI_UPD_NET ? "rede"
                                                                       : echofi_fw_reason((echofi_fw_err) g_upd.why)};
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
    g_event = (echofi_event_t){.fetch_only = 1};
    snprintf(g_event_owner, sizeof g_event_owner, "%s", g_owner);
    if (auth_ready() && cloud_spawn() == 0) g_fetch = FETCH_RUNNING;
    else {
        g_fetch = FETCH_NONE;
        g_fetched = 1;
    }
}

/* What reached the database. Returns 1 if only the confirmation of the settings didn't get in. */
static int upload_accepted(int raw)
{
    if (g_event.door >= 0) g_sent.door = (uint8_t) g_event.door;
    if (g_sent.off == g_event.air) g_sent.off = EF_OFF_NONE;
    if (strcmp(g_event_owner, g_owner)) g_sent.door = DOOR_NOT_SENT;
    sent_save();
    if (g_res.reported && g_event.applied == g_applied.version) {
        g_applied.reported = 1;
        applied_save();
        return 0;
    }
    return g_event.applied && !g_sent.off && g_sent.door == raw;
}

/* Takes the result of the network task, if it finished. */
static void cloud_finish(int raw)
{
    if (g_cloud_done == CLOUD_RUNNING) return;
    if (g_res.auth_changed) auth_save();
    int ok = g_cloud_done == CLOUD_OK, fetch_only = g_event.fetch_only;
    int confirmation_only = ok && !fetch_only && upload_accepted(raw);
    echofi_sync_done(&g_sync, ok, g_cloud_abort, fetch_only, confirmation_only);
    if (ok && !fetch_only) g_check_due = 0;
    if (g_download) {
        g_download = 0;
        echofi_update_ended(&g_upd, g_dl_why, g_door_abort);
        update_save();
        g_check_due = 1; /* tell the app how it went */
        echofi_sync_settings_applied(&g_sync);
        if (!g_dl_why) {
            ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: update %u in place, restarting", (unsigned) g_upd.version);
            CMD_ExecuteCommand("reboot", 0);
        }
    }
    if (fetch_only && g_fetch == FETCH_RUNNING) {
        g_fetch = FETCH_NONE;
        g_fetched = 1;
    }
    g_cloud_done = CLOUD_RUNNING;
    g_cloud_busy = 0;
}

/* With nothing else to do: starts the update the app asked for. 1 = started or about to report. */
static int update_step(int raw, int door_open)
{
    if (!ECHOFI_FW_CLOUD || g_upd_tried || !g_owner[0] || g_cloud_busy || ef_air_busy() || g_fetch != FETCH_NONE ||
        !Main_HasWiFiConnected())
        return 0;
    int changed, due = echofi_update_due(&g_upd, ECHOFI_FW_VERSION, echofi_battery_pct(ef_battery_mv()),
                                         raw == door_open ? door_open : -1, &changed);
    if (changed) { /* gave up or weak batteries: tell the app */
        update_save();
        g_check_due = 1;
        echofi_sync_settings_applied(&g_sync);
        return 1;
    }
    if (!due || ef_battery_mv() < 0) return 0;
    g_upd_tried = 1;
    if (ef_cred_keep() != 0) { /* the new firmware has no built-in key: it must be in the files */
        snprintf(g_cloud_err, sizeof g_cloud_err, EF_ERR_NO_SPACE);
        return 0;
    }
    echofi_update_started(&g_upd);
    update_save();
    g_door_abort = 0;
    g_dl_deadline = ef_millis() + ECHOFI_UPDATE_MAX_S * 1000u;
    g_download = 1;
    if (cloud_start(raw) != 0) {
        g_download = 0;
        echofi_update_ended(&g_upd, ECHOFI_UPD_NET, 0);
        update_save();
        return 0;
    }
    return 1;
}

/* One step per second. Returns 1 while it is worth staying awake for the cloud. Failed: gives up
 * until the door changes again or the sensor wakes up again (stays pending). */
int ef_cloud_second(int raw, int door_open, int quiet_recheck)
{
    cloud_finish(raw);
    if (g_download && raw == 1 && !g_door_abort) { /* the door comes first */
        g_door_abort = 1;
        g_cloud_abort = 1;
    }
    /* during a conversation with the air conditioner the settings wait: it uses the ones in effect when it started */
    if (echofi_sync_take_fresh(&g_sync, ef_air_busy()) && g_owner[0] && !strcmp(g_event_owner, g_owner)) {
        if (remote_apply()) {
            echofi_sync_settings_applied(&g_sync);
            g_reconfigure = 1;
        }
        if (ECHOFI_FW_CLOUD && g_res.remote[0] &&
            echofi_update_request(&g_upd, g_res.remote, ECHOFI_FW_VERSION))
            update_save();
    }
    fetch_step();
    echofi_sync_in_t in = {.raw = raw,
                           .door_open = door_open,
                           .quiet_recheck = quiet_recheck,
                           .fetching = g_fetch != FETCH_NONE || g_fetched,
                           .has_owner = g_owner[0] != 0,
                           .busy = g_cloud_busy,
                           .applied_reported = g_applied.reported,
                           .off_pending = g_sent.off,
                           .sent_door = g_sent.door,
                           .air_busy = ef_air_busy(),
                           .wifi = Main_HasWiFiConnected(),
                           .check_due = g_check_due};
    echofi_sync_out_t out = echofi_sync_step(&g_sync, &in);
    if (out.upload && cloud_start(raw) != 0) echofi_sync_start_failed(&g_sync);
    if (!out.hold && update_step(raw, door_open)) return 1;
    return out.hold || g_cloud_busy;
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
