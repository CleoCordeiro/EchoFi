/* Configuration Bluetooth LE: what the driver provides to the protocol (echofi_ble_proto.c). */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI && ECHOFI_BLE

#include "../../littlefs/our_lfs.h"

extern int bk_rand(void);

#define BLE_NEXT_FILE "echofi_ble_next" /* the button asked for Bluetooth: open it on the next boot */
#define BLE_PASS_FILE "echofi_ble_pass" /* Bluetooth password; without the file the factory one applies */
static char g_wifi_ssid[33], g_wifi_pass[64]; /* held until SAVE */
static int g_wifi_staged;
static int g_held_pin = -1;   /* pin with no role that the person held to open Bluetooth */
/* button pressed, or restart requested by it: don't sleep */
static enum { BTN_IDLE, BTN_HELD, BTN_RESTARTING } g_btn_busy;

/* Levels of all pins: the app compares readings while the person moves the magnet or the button.
 * Pins with no role become inputs with the requested pull (a restart undoes it). */
static int ble_pins(void *ctx, int pull, char *out, size_t max)
{
    (void) ctx;
    ef_pins_pull(pull);
    uint32_t level = ef_pins_level();
    int n = snprintf(out, max, "{\"ok\":true,\"mask\":%u,\"level\":%u,\"pull\":%d}", (unsigned) EF_PIN_MASK, (unsigned) level, pull);
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int ble_get_state(void *ctx, char *out, size_t max)
{
    (void) ctx;
    char cfgj[ECHOFI_SETTINGS_JSON_MAX], ssid[72], test[81];
    echofi_pins_t pins = ef_pins_get();
    echofi_settings_t set = ef_settings_get();
    echofi_settings_to_json(&set, cfgj, sizeof cfgj);
    snprintf(test, sizeof test, "%s", ef_air_test_text());
    echofi_utf8_trim(test);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    int n = 0;
    for (int short_ = 0; short_ < 2; short_++) { /* didn't fit: goes without the test text */
    n = snprintf(out, max,
                     "{\"ok\":true,\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s,\"staged\":%s},\"cfg\":%s,"
                     "\"pins\":{\"door\":%d,\"btn\":%d,\"pull\":%d,\"level\":%d},"
                     "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},\"pass_default\":%s,\"heap\":%u,\"left\":%u,"
                     "\"battery_mv\":%d,\"battery_pct\":%d,\"cloud_id\":\"%s\",\"owner\":%s}",
                     ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(), Main_HasWiFiConnected() ? "true" : "false",
                     g_wifi_staged ? "true" : "false", cfgj, pins.door, pins.btn, pins.pull,
                     ef_door_pin() < 0 ? -1 : ef_door_level(), ef_cert_present() ? "true" : "false",
                     ef_key_present() ? "true" : "false",
                     ef_air_test_state(), short_ ? "" : test,
                     ef_file_exists(BLE_PASS_FILE) ? "false" : "true", (unsigned) xPortGetFreeHeapSize(), EchoFiBle_SecondsLeft(),
                     ef_battery_mv(), echofi_battery_pct(ef_battery_mv()),
                     ef_cloud_uid(), ef_cloud_owner()[0] ? "true" : "false");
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
    echofi_pins_t pins = ef_pins_get();
    char owner[ECHOFI_UID_MAX];
    int has = echofi_owner_from_json(json, owner);
    if (has < 0 || echofi_pins_from_json(&pins, json, EF_PIN_MASK) != 0) return -1; /* check everything before changing anything */
    /* the app didn't find the button, but it was used to open this session */
    if (pins.btn < 0 && pins.door >= 0 && pins.door != g_held_pin) pins.btn = g_held_pin;
    if (ef_settings_update(ef_edit_json, json) != EF_SETTINGS_OK) return -1;
    ef_pins_apply(&pins);
    return has ? ef_cloud_owner_set(owner) : 0;
}

static int ble_put_file(void *ctx, int slot, const uint8_t *data, size_t len)
{
    (void) ctx;
    init_lfs(1);
    if (!lfs_present()) return -1;
    lfs_mkdir(&lfs, "echofi"); /* already existing is not an error */
    return echofi_storage_write(slot == EFB_SLOT_PEM ? ECHOFI_CERT_FILE : ECHOFI_KEY_FILE, data, (int) len);
}

static int ble_scan(void *ctx, char *out, size_t max)
{
    (void) ctx;
    return ef_scan_json("{\"ok\":true,", out, max);
}

static int ble_test(void *ctx)
{
    (void) ctx;
    echofi_settings_t set = ef_settings_get();
    if (!set.ip[0] && !set.di[0]) return 2; /* choose the air conditioner first */
    return ef_air_start_read(set.ip, set.port, set.di) == 0 ? 0 : 1;
}

static int ble_save(void *ctx)
{
    (void) ctx;
    if (g_wifi_staged) {
        CFG_SetWiFiSSID(g_wifi_ssid);
        CFG_SetWiFiPass(g_wifi_pass);
        HAL_DisableEnhancedFastConnect(); /* new network: no channel/key shortcut */
    }
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    ef_led_confirm();
    RESET_ScheduleModuleReset(2); /* saves and restarts in 2 s (the response goes out first) */
    return 0;
}

static void ble_exit(void *ctx)
{
    (void) ctx;
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    g_wifi_staged = 0;
}

/* send, id, seconds_left and exit_ are handled by echofi_ble.c (exit_ calls this one first) */
static const efb_host_t g_ble_host = {NULL, NULL, NULL, ble_get_state, ble_set_wifi, ble_set_cfg, ble_put_file,
                                      ble_scan, ble_test, ble_save, ble_exit, NULL,
                                      ble_get_pass, ble_set_pass, ble_random, ble_pins};

static void ble_start(void)
{
    int r = EchoFiBle_Start(&g_ble_host);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: Bluetooth %s",
                r == 0 ? "on" : (r == 1 ? "already on" : "failed to start (memory, or there was already a session in this boot: restart)"));
}

/* Long press. The stack only opens once per boot: if it already did, leave a note and restart. */
static void ble_from_button(void)
{
    if (!EchoFiBle_Used()) { ble_start(); return; }
    byte one = 1;
    if (echofi_storage_write(BLE_NEXT_FILE, &one, 1) != 0) return;
    g_btn_busy = BTN_RESTARTING;
    RESET_ScheduleModuleReset(1);
}

/* Holding the button for ECHOFI_HOLD_S seconds turns Bluetooth on. With no known pin, any pin with
 * no role that leaves its resting level for that long counts (a magnet not yet configured counts
 * too). */
void ef_ble_button_second(void)
{
    static echofi_hold_t hold;
    static int held;
    if (g_btn_busy == BTN_RESTARTING) return;
    g_btn_busy = BTN_IDLE;
    if (EchoFiBle_Active()) {
        memset(&hold, 0, sizeof hold);
        held = 0;
        return;
    }
    int down = ef_button_pressed();
    if (down >= 0) {
        static int stale = -1;
        down = echofi_hold_filter(&stale, g_rebootReason == ECHOFI_REASON_TIMER, down);
        held = down ? held + 1 : 0;
        g_btn_busy = down && held <= ECHOFI_HOLD_S ? BTN_HELD : BTN_IDLE; /* stuck: doesn't keep awake */
        if (held == ECHOFI_HOLD_S) ble_from_button();
        return;
    }
    ef_pins_pull(1);
    uint32_t level = ef_pins_level();
    int pin = echofi_hold_step(&hold, ef_pins_free(), level);
    g_btn_busy = hold.pending ? BTN_HELD : BTN_IDLE;
    if (pin < 0) return;
    if (!((level >> pin) & 1)) { /* the Button role is "pressed = low" */
        g_held_pin = pin;
        echofi_pins_t p = ef_pins_get();
        if (p.door >= 0) { /* the magnet is already known, so this one is the button */
            p.btn = pin;
            ef_pins_apply(&p);
        }
    }
    ble_from_button();
}

/* Opens Bluetooth by itself, once per boot: when the batteries go in or after an ordinary restart,
 * only if configuration is still missing or the button asked. A configured sensor opens it only
 * with the button. Crashes and deep sleep (magnet, timer) never open it. At 8 s and not after 30 s:
 * if Bluetooth brings the board down, OpenBeken counts short boots and, after a few, starts in safe
 * mode. */
#define BLE_AUTO_S 8
void ef_ble_auto(void)
{
    static int s;
    if (s >= BLE_AUTO_S || ++s < BLE_AUTO_S) return;
    int missing = !CFG_GetWiFiSSID()[0] || !ef_settings_get().di[0] || ef_door_pin() < 0 || !ef_cert_present() ||
                  !ef_key_present();
    int asked = ef_file_exists(BLE_NEXT_FILE);
    if (asked) lfs_remove(&lfs, BLE_NEXT_FILE); /* valid for one boot only */
    if ((g_rebootReason == ECHOFI_REASON_POWER_ON || g_rebootReason == ECHOFI_REASON_RESTART) && (missing || asked)) ble_start();
}

commandResult_t ef_cmd_ble(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "stop")) EchoFiBle_Stop();
    else if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "resetpass")) {
        init_lfs(1);
        lfs_remove(&lfs, BLE_PASS_FILE); /* back to the factory password */
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: Bluetooth password reset to factory");
    }
    else ble_start();
    return CMD_RES_OK;
}

int ef_ble_button_busy(void) { return g_btn_busy != BTN_IDLE; }

#endif
