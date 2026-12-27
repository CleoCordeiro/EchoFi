/* Update asked by the app (settings/<id>: "update" = version, "update_id" = when it was asked):
 * whether to download it now. No network or flash (tested on the PC in host/test_update.c). */
#ifndef ECHOFI_UPDATE_H
#define ECHOFI_UPDATE_H
#include <stdint.h>

#define ECHOFI_UPDATE_TRIES 3 /* per request; a door that opens in the middle doesn't count */
#define ECHOFI_UPDATE_MIN_PCT 20 /* batteries */
#define ECHOFI_UPDATE_MAX_S 300 /* longest download */
#define ECHOFI_CHECK_S 43200u /* with the door closed, also look once every 12 h */

enum { ECHOFI_UPD_NONE, ECHOFI_UPD_DOWNLOADING, ECHOFI_UPD_WAITING, ECHOFI_UPD_BATTERY, ECHOFI_UPD_FAILED };

typedef struct {
    uint32_t id, version; /* the request; id 0 = none */
    uint8_t tries, state, why, spare; /* why: echofi_fw_err, or ECHOFI_UPD_NET */
} echofi_update_t; /* kept in flash as is */

#define ECHOFI_UPD_NET 255

/* Takes the request from settings (0, 0 = none). Returns 1 if the record changed. */
int echofi_update_request(echofi_update_t *u, const char *json, uint32_t running);

/* 1 = download now. door_open: 1/0/-1; battery_pct < 0 = no reading. Sets state BATTERY or FAILED
 * when that is the answer; *changed = 1 if the record changed. */
int echofi_update_due(echofi_update_t *u, uint32_t running, int battery_pct, int door_open, int *changed);

/* Before downloading (counts the try, so that a battery that dies in the middle counts too). */
void echofi_update_started(echofi_update_t *u);
/* why = 0: applied. aborted: the door opened, try again later. */
void echofi_update_ended(echofi_update_t *u, int why, int aborted);

const char *echofi_update_state(const echofi_update_t *u);

#endif
