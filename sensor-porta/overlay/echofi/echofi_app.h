/* Interface between the EchoFi driver modules (only they include this file). Each module keeps its
 * own state in static variables and exposes what the others use. */
#ifndef ECHOFI_APP_H
#define ECHOFI_APP_H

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

#include "echofi_air.h"
#include "echofi_cloud.h"
#include "echofi_coap.h"
#include "echofi_door.h"
#include "echofi_hold.h"
#include "echofi_led.h"
#include "echofi_settings.h"
#include "echofi_storage.h"
#include "echofi_sync.h"
#include "echofi_text.h"
#include "echofi_update.h"
#if ECHOFI_BLE
#include "echofi_ble.h"
#endif

#if PLATFORM_BK7238
#define LED_PIN 15
#define DOOR_PIN_FACTORY 22
#define BTN_PIN_FACTORY 14
#define BATT_EN_PIN 23 /* driving it to 1 connects the battery divider */
/* P20 (ADC3): half the battery voltage. The original firmware asks for channel index 2, which in
 * Tuya's adapter is converter channel 3, that is P20, not P24 (ADC2). */
#define BATT_ADC_PIN 20
#include "../../hal/hal_adc.h"
#include <include.h>
#include <saradc_pub.h>
#define BATT_EVERY_S 60
#endif

#define EF_ERR_NO_SPACE "sem espaço na memória do sensor" /* shown to the user */

/* ---- echofi_net.c ---- */
int ef_task_start(const char *name, beken_thread_function_t fn); /* 8 KB stack; 0 = started */
uint32_t ef_millis(void);
int ef_net_send(void *ctx, const unsigned char *buf, size_t len);
int ef_net_recv(void *ctx, unsigned char *buf, size_t len);
int ef_net_recv_timeout(void *ctx, unsigned char *buf, size_t len, uint32_t ms);

/* ---- echofi_config_store.c ---- */
#define EF_CONFIG_FILE "echofi_config.json"
enum { EF_SETTINGS_OK = 0, EF_SETTINGS_EINVAL = -1, EF_SETTINGS_EWRITE = -2 };
typedef int (*ef_settings_edit_t)(echofi_settings_t *s, const void *ctx); /* 0 = accept */
void ef_store_init(void);
echofi_settings_t ef_settings_get(void);
int ef_settings_update(ef_settings_edit_t edit, const void *ctx);
int ef_edit_json(echofi_settings_t *s, const void *json);
int ef_edit_remote(echofi_settings_t *s, const void *json);
int ef_door_inv(void); /* no lock: only for the 1 s task and the LED */
int ef_file_exists(const char *name);
void ef_shrink_file(const char *name);
int ef_upload_write(const char *name, const void *data, int len);
byte *ef_cert_read(void); /* the caller frees it */
byte *ef_key_read(void);
int ef_cert_present(void);
int ef_key_present(void);
/* Writes the built-in air conditioner key to the files, if they are missing: an update from the
 * internet has none built in. 0 = the files are there (or there is nothing built in). */
int ef_cred_keep(void);

/* ---- echofi_discovery.c ---- */
int ef_discover(echofi_found_t *out, int max, const char *want_di);
int ef_scan_json(const char *head, char *out, size_t max);

/* ---- echofi_air_task.c ---- */
int ef_air_start_read(const char *ip, int port, const char *di);
void ef_air_start_off(int periodic);
int ef_air_busy(void);
int ef_air_take_result(void);
int ef_air_sent(void);
int ef_air_periodic(void);
void ef_air_save_new_address(void);
void ef_air_error_load(void);
const char *ef_air_last(void);
const char *ef_air_error(void);
const char *ef_air_test_text(void);
const char *ef_air_test_state(void); /* "idle", "running" or "done" */

/* ---- echofi_board.c ---- */
int ef_is_button(int role);
int ef_button_pressed(void);
void ef_factory_pins(void);
void ef_door_pin_setup(void);
int ef_door_pin(void);
int ef_door_level(void);
int ef_door_read(void);
void ef_battery_read(void);
void ef_battery_second(int sleeping);
int ef_battery_mv(void);
void ef_led_init(void);
void ef_led_wifi_second(void);
void ef_led_confirm(void);
#if ECHOFI_BLE
/* Pins that exist on both BK7231N and BK7238, except P10/P11 (the flashing serial port). */
#define EF_PIN_MASK 0x15F3C3C3u /* 0,1,6-9,14-17,20-24,26,28 */
echofi_pins_t ef_pins_get(void);
void ef_pins_apply(const echofi_pins_t *p);
uint32_t ef_pins_free(void);
void ef_pins_pull(int pull);
uint32_t ef_pins_level(void);

/* ---- echofi_ble_host.c ---- */
void ef_ble_auto(void);
void ef_ble_button_second(void);
int ef_ble_button_busy(void);
commandResult_t ef_cmd_ble(const void *context, const char *cmd, const char *args, int flags);
#endif

/* ---- echofi_cloud_task.c ---- */
enum { EF_OFF_NONE = 0, EF_OFF_DONE = 1, EF_OFF_FAILED = 2 }; /* stored and sent as is */
void ef_cloud_load(void);
int ef_cloud_second(int raw, int door_open, int quiet_recheck);
void ef_cloud_abort(void);
int ef_cloud_owner_set(const char *uid);
const char *ef_cloud_uid(void);
const char *ef_cloud_owner(void);
const char *ef_cloud_error(void);
void ef_cloud_report_off(int news);
void ef_cloud_fetch_request(void);
void ef_cloud_fetch_cancel(void);
int ef_cloud_take_fetched(void);
int ef_cloud_take_reconfigure(void);

/* ---- echofi_http.c ---- */
/* Pieces of the state JSON shared by the page and Bluetooth. ef_wifi_json leaves the object open. */
int ef_wifi_json(char *out, size_t max);
void ef_cert_json(char *out, size_t max);
int echofi_http(http_request_t *r);

/* ---- drv_echofi.c ---- */
typedef struct {
    uint32_t wakes, awake_s;
} ef_diag_t;
typedef struct {
    uint32_t n, total_ms, max_ms, last_ms, off, fail;
} ef_checks_t;
void ef_heap_note(void);
size_t ef_heap_min(void);
const ef_diag_t *ef_diag(void);
const ef_checks_t *ef_checks(void);
const echofi_door_t *ef_door(void);
void ef_touch(void);

#endif /* ENABLE_DRIVER_ECHOFI */
#endif
