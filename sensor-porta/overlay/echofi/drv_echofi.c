/* EchoFi driver: configuration page (/echofi), air conditioner reading and commands.
 *   EchoFiHeap                  free heap now
 *   EchoFiAirRead <ip> [port]   DTLS handshake + GET /oic/d + GET /power/vs/0 (read only)
 *   EchoFiBle [start|stop|resetpass]  configuration Bluetooth LE (docs/ble-gatt.md); holding the
 *                               button for 5 s does the same as `EchoFiBle start`
 * Door: reads the magnet, sleeps between events and turns the air conditioner off by the rule in
 * echofi_logic (door still open after wait_s). Starts by itself when a pin has the role
 * DoorSensorWithDeepSleep; without that pin, `startDriver EchoFi` only opens the page.
 * Air conditioner certificate: echofi/client.pem and echofi/client.key in LittleFS (the page
 * uploads
 * them through OpenBeken's /api/lfs/); without them, the copy embedded by a local build, if any
 * (ECHOFI_CERT_DIR in build.sh).
 * Factory pins (BK7238): magnet on P22 with pull-up and button on P14.
 * The only POST to the air conditioner is the turn-off one, in air_off_task.
 * Cloud: with an owner configured, every open/close and every turn-off goes to Firebase
 * (echofi_cloud.h, docs/firebase.md). Before turning the air conditioner off, the sensor fetches
 * the
 * latest automation; with no answer within ECHOFI_FETCH_MAX_S, it acts on the stored one. The rest
 * of the cloud work is secondary. */
#include "../../new_common.h"
#include "../../new_pins.h"
#include "../../new_cfg.h"
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "../../littlefs/our_lfs.h"

/* echofi_ota_hal.inc: an update is being received */
extern int echofi_ota_active(void);

static size_t g_heap_min = (size_t) -1;

/* To measure battery use: how many times it woke up and how long the previous cycle lasted. Written
 * once per cycle, when going to sleep (a cycle that hangs is not counted). */
#define DIAG_FILE "echofi_diag"
static ef_diag_t g_diag;

/* Only the timer wake-ups (air conditioner checks): how many, how long awake and the outcome. */
#define CHECKS_FILE "echofi_checks"
static ef_checks_t g_checks;

static void diag_load(void)
{
    echofi_storage_read_exact(DIAG_FILE, &g_diag, sizeof g_diag); /* different size: start from zero */
    g_diag.wakes++;
    echofi_storage_read_exact(CHECKS_FILE, &g_checks, sizeof g_checks);
}

void ef_heap_note(void)
{
    size_t h = xPortGetFreeHeapSize();
    if (h < g_heap_min) g_heap_min = h;
}

/* ---- door: magnet, sleep and turning the air conditioner off ---- */
#define DOOR_FILE "echofi_state" /* echofi_saved_t: survives deep sleep */
#define CONFIG_CHECK_S 10
static echofi_door_t g_door;
static echofi_saved_t g_saved;
static int g_sleeping;
static int g_sleep_level = -1; /* magnet level used in the decision to sleep */
/* the door changed between the decision and the sleep: the 1 s wake-up is not an expired deadline */
#define MOVED_FILE "echofi_moved"
static volatile int g_touched;
static int g_turned_off; /* actually turned it off during this wake-up */
static int g_recheck_wake; /* number of the periodic check that woke the sensor; 0 = not one */

static void door_save(void)
{
    echofi_saved_t s = echofi_door_saved(&g_door);
    if (s.tries == g_saved.tries && s.in_air == g_saved.in_air && s.recheck == g_saved.recheck) return;
    byte b[3] = {s.tries, s.in_air, s.recheck};
    if (echofi_storage_write(DOOR_FILE, b, 3) == 0) g_saved = s;
    else ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: could not write %s", DOOR_FILE);
}

static void door_init(void)
{
    ef_factory_pins();
    ef_door_pin_setup();
    ef_cloud_load();
    ef_air_error_load();
    byte st[3] = {0, 0, 0}; /* the previous firmware wrote 2 bytes */
    if (echofi_storage_read_exact(DOOR_FILE, st, 3) == 0 || echofi_storage_read_exact(DOOR_FILE, st, 2) == 0) {
        g_saved.tries = st[0];
        g_saved.in_air = st[1] <= 2 ? st[1] : 0;
        g_saved.recheck = st[2];
    }
    int moved = ef_file_exists(MOVED_FILE);
    if (moved) {
        lfs_remove(&lfs, MOVED_FILE);
        if (g_rebootReason == ECHOFI_REASON_TIMER)
            g_rebootReason = ECHOFI_REASON_PIN; /* for everyone else, it was the magnet */
    }
    if (g_rebootReason == ECHOFI_REASON_TIMER) g_recheck_wake = g_saved.recheck;
    echofi_wake_t wake = echofi_door_wake(g_rebootReason, moved);
    echofi_cfg_t rule = ef_settings_get().rule;
    /* power-on or requested restart: stay awake for a while to be configured; after a crash, don't */
    echofi_door_start(&g_door, &rule, &g_saved, wake,
                      g_rebootReason == ECHOFI_REASON_POWER_ON || g_rebootReason == ECHOFI_REASON_RESTART);
}

/* What the last conversation with the air conditioner ended with. */
static int take_air_result(void)
{
    int result = ef_air_take_result();
    if (result == ECHOFI_AIR_NONE) return result;
    /* goes with the next upload: only when it actually turned off, or failed outside the periodic
     * checks (otherwise it would repeat every 10 min) */
    int news = result == ECHOFI_AIR_OK ? (ef_air_sent() ? EF_OFF_DONE : EF_OFF_NONE)
                                       : (ef_air_periodic() ? EF_OFF_NONE : EF_OFF_FAILED);
    if (news == EF_OFF_DONE) g_turned_off = 1;
    if (g_recheck_wake || g_rebootReason == ECHOFI_REASON_TIMER) {
        g_checks.off += news == EF_OFF_DONE;
        g_checks.fail += result != ECHOFI_AIR_OK;
    }
    if (news != EF_OFF_NONE) ef_cloud_report_off(news);
    return result;
}

/* An air conditioner is chosen and there is a certificate. Reads flash, so only every
 * CONFIG_CHECK_S or when something may have changed. */
static int is_configured(int touched, int reconfigure)
{
    static int configured, check;
    if (reconfigure) configured = check = 0;
    if (touched || (!configured && --check <= 0)) {
        check = CONFIG_CHECK_S;
        configured = ef_settings_get().di[0] && ef_cert_present() && ef_key_present();
    }
    return configured;
}

/* Saves what measures battery use and asks OpenBeken to sleep (sleep_s 0 = magnet only). */
static void go_to_sleep(uint32_t sleep_s)
{
    /* door closed and an account: wake up now and then to see whether the app asked for something */
    if (!sleep_s && g_door.open == 0 && ef_cloud_owner()[0]) sleep_s = ECHOFI_CHECK_S;
    g_sleeping = 1;
    g_sleep_level = ef_door_level();
    if ((g_sleep_level ^ ef_settings_get().door_inv) != g_door.open) g_sleep_level ^= 1; /* already changed */
    /* sleeping on purpose is a successful boot; without this, 5 short door openings (less than
     * 30 s awake) would put OpenBeken in safe mode, with no driver at all */
    HAL_FlashVars_SaveBootComplete();
    g_diag.awake_s = ef_millis() / 1000;
    echofi_storage_write(DIAG_FILE, &g_diag, sizeof g_diag);
    if (g_rebootReason == ECHOFI_REASON_TIMER && g_door.open != 0) { /* air conditioner checks */
        uint32_t ms = ef_millis();
        g_checks.n++;
        g_checks.total_ms += ms;
        g_checks.last_ms = ms;
        if (ms > g_checks.max_ms) g_checks.max_ms = ms;
        echofi_storage_write(CHECKS_FILE, &g_checks, sizeof g_checks);
    }
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: sleeping (%u s; 0 = magnet only)", (unsigned) sleep_s);
    g_pinDeepSleepWakeUp = sleep_s;
    g_bWantPinDeepSleep = true;
}

static void door_execute(echofi_door_out_t out)
{
    if (out.what == ECHOFI_DO_FETCH) {
        ef_cloud_fetch_request();
    } else if (out.what == ECHOFI_DO_AIR_OFF) {
        ef_cloud_fetch_cancel();
        ef_air_start_off(g_door.st.recheck != 0);
    } else if (out.what == ECHOFI_DO_SLEEP) {
        go_to_sleep(out.sleep_s);
    }
}

static void door_second(void)
{
    if (g_sleeping) return;
    ef_air_save_new_address();
    int touched = g_touched;
    g_touched = 0;
    int result = take_air_result();
    int raw = ef_door_read();
    int cloud_hold = ef_cloud_second(raw, g_door.open, g_recheck_wake > 1 && !g_turned_off);
    int fetched = ef_cloud_take_fetched();
    int configured = is_configured(touched, ef_cloud_take_reconfigure());
    echofi_door_in_t in = {.open = raw,
                           .configured = configured,
                           .can_send = Main_HasWiFiConnected() && !ef_air_busy(),
                           .keep_awake = ef_air_busy() || cloud_hold || OTA_GetProgress() != -1 || echofi_ota_active(),
                           .touched = touched,
                           .air_result = result,
                           .fetched = fetched};
#if ECHOFI_BLE
    if (EchoFiBle_Active() || ef_ble_button_busy()) in.keep_awake = 1;
#endif
    g_door.rule = ef_settings_get().rule;
    echofi_door_out_t out = echofi_door_second(&g_door, &in);
    if (g_door.open == 0) ef_cloud_fetch_cancel();
    door_save(); /* before talking to the air conditioner or sleeping */
    door_execute(out);
}

/* Called by the patch in new_pins.c (same task as the driver), right before sleeping, with the
 * wake-up edge already chosen. If the door changed since the decision, the sensor would wait for
 * the wrong change: sleep only 1 s, to wake up and reevaluate. */
unsigned EchoFi_SleepCheck(unsigned sleep_s)
{
    if (!g_sleeping || ef_door_pin() < 0 || ef_door_level() == g_sleep_level) return sleep_s;
    /* without the mark, the wake-up would look like an expired deadline and turn the air off at once */
    if (echofi_storage_write(MOVED_FILE, "1", 1) != 0) return sleep_s;
    return 1;
}

/* ---- commands ---- */
static commandResult_t CMD_AirRead(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_CheckArgsCountAndPrintWarning(cmd, 1)) return CMD_RES_NOT_ENOUGH_ARGUMENTS;
    int port = Tokenizer_GetArgsCount() > 1 ? Tokenizer_GetArgInteger(1) : ECHOFI_DTLS_PORT;
    return ef_air_start_read(Tokenizer_GetArg(0), port, "") == 0 ? CMD_RES_OK : CMD_RES_ERROR;
}

static commandResult_t CMD_Heap(const void *context, const char *cmd, const char *args, int flags)
{
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: free heap %u (lowest seen %u)", (unsigned) xPortGetFreeHeapSize(),
                (unsigned) g_heap_min);
    return CMD_RES_OK;
}

void EchoFi_Init(void)
{
    ef_store_init();
    if (g_rebootReason != ECHOFI_REASON_PIN &&
        g_rebootReason != ECHOFI_REASON_TIMER) { /* not on every wake-up, to spare the flash */
        ef_shrink_file(EF_CONFIG_FILE);
        ef_shrink_file(ECHOFI_NAMES_FILE);
    }
    door_init();
    ef_cred_keep();
    diag_load();
    ef_battery_read(); /* after door_init, which tells which pin is the magnet's */
    ef_led_init();
    CMD_RegisterCommand("EchoFiHeap", CMD_Heap, NULL);
    CMD_RegisterCommand("EchoFiAirRead", CMD_AirRead, NULL);
#if ECHOFI_BLE
    CMD_RegisterCommand("EchoFiBle", ef_cmd_ble, NULL);
#endif
    HTTP_RegisterCallback("/echofi", HTTP_ANY, echofi_http, 1);
}

void EchoFi_OnEverySecond(void)
{
    ef_heap_note();
#if ECHOFI_BLE
    if (!g_sleeping) {
        ef_ble_auto();
        ef_ble_button_second(); /* before the door: a pressed button holds off sleep */
    }
#endif
    ef_led_wifi_second();
    ef_battery_second(g_sleeping);
    door_second();
}

size_t ef_heap_min(void) { return g_heap_min; }
const ef_diag_t *ef_diag(void) { return &g_diag; }
const ef_checks_t *ef_checks(void) { return &g_checks; }
const echofi_door_t *ef_door(void) { return &g_door; }
void ef_touch(void) { g_touched = 1; }

#endif
