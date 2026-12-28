/* Sensor configuration (stored in echofi_config.json in LittleFS). Portable and with no I/O:
 * validates and converts from/to JSON. */
#ifndef ECHOFI_SETTINGS_H
#define ECHOFI_SETTINGS_H

#include <stddef.h>
#include <stdint.h>

#include "echofi_logic.h"

#define ECHOFI_SETTINGS_JSON_MAX 200 /* largest settings JSON, with the final 0 */

typedef struct {
    char di[37]; /* air conditioner identifier (empty = none chosen) */
    char ip[16]; /* last known IP (just a hint; the di rules) */
    uint16_t port; /* secure port of the air conditioner (49154) */
    echofi_cfg_t rule; /* wait, interval, attempts */
    uint8_t door_inv; /* 1 = pin at high level with the door closed */
} echofi_settings_t;

#define ECHOFI_WAIT_MIN_S 30
#define ECHOFI_WAIT_MAX_S 3600
#define ECHOFI_RETRY_MIN_S 10
#define ECHOFI_RETRY_MAX_S 600
#define ECHOFI_TRIES_MAX 10

void echofi_settings_defaults(echofi_settings_t *s);

/* 1 if the values are within limits and di/ip have a valid format. */
int echofi_settings_valid(const echofi_settings_t *s);

/* Writes the JSON (always with '\0'). Returns the size or -1 if it doesn't fit. */
int echofi_settings_to_json(const echofi_settings_t *s, char *out, size_t max);

/* Reads the JSON over s (absent fields stay as they are). Only accepts if the result is valid;
 * otherwise s doesn't change. 0 = ok, -1 = error. */
int echofi_settings_from_json(echofi_settings_t *s, const char *json);

/* Settings coming from Firebase (settings/<id>): only di, ip, port, wait_s, retry_s and max_tries; the rest
 * is ignored. Changing the di forgets the previous one's address (the sensor searches for the new
 * one). 0 = ok, -1 = invalid (s doesn't change). */
int echofi_settings_from_remote(echofi_settings_t *s, const char *json);

/* Magnet and button pins. They are not stored in the EchoFi file: they are OpenBeken pin roles. */
typedef struct {
    int door; /* -1 = none */
    int btn; /* -1 = none */
    int pull; /* internal pull of the magnet: 0 = none, 1 = up, 2 = down */
} echofi_pins_t;
#define ECHOFI_PIN_NONE 255 /* in JSON: "none" */

/* Reads "door_pin", "btn_pin" and "door_pull" (all optional) over p. `mask` says which pins exist
 * and may be used. 0 = ok, -1 = error (p doesn't change). */
int echofi_pins_from_json(echofi_pins_t *p, const char *json, uint32_t mask);

/* Name the owner gave to the air conditioner `di`, read from echofi/nomes.json ({"<di>":"<name>"}).
 * Returns the size in bytes; 0 if there is none. Never cuts a UTF-8 character in half. */
size_t echofi_name_from_json(const char *json, const char *di, char *out, size_t max);

#define ECHOFI_NAME_CHARS 24
#define ECHOFI_GENERIC_NAME "Ar-condicionado"

typedef struct {
    char di[37];
    char ip[16];
    uint16_t port;
} echofi_found_t;

/* Search response: <head>"found":[{di,ip,port,name}]}. The name comes from names_json (nomes.json;
 * may be NULL), with up to ECHOFI_NAME_CHARS characters; without a name, the generic one. If space
 * runs out, the stored name becomes the generic one before any device is left out. Returns the size
 * or -1. */
int echofi_found_to_json(const echofi_found_t *f, int n, const char *names_json, const char *head, char *out,
                         size_t max);

/* Batteries: same curve as the original firmware (2400 mV = 0 %, 3000 mV = 100 %). -1 without a reading. */
int echofi_battery_pct(int mv);

/* Battery voltage in mV from the ADC reading (P20 sees half) and the chip calibration (readings
 * that correspond to 1 V and 2 V on the pin). -1 if the reading or the calibration is unusable. */
int echofi_battery_mv(int raw, int cal_1v, int cal_2v);

#endif
