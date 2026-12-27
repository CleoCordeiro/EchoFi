#include "echofi_update.h"

#include <string.h>

#include "echofi_json.h"

static uint32_t number(const char *json, const char *key)
{
    const char *v = echofi_json_value(json, key);
    uint32_t n = 0;
    if (!v) return 0;
    for (; *v >= '0' && *v <= '9'; v++) {
        if (n > (UINT32_MAX - (uint32_t) (*v - '0')) / 10) return 0;
        n = n * 10 + (uint32_t) (*v - '0');
    }
    return n;
}

int echofi_update_request(echofi_update_t *u, const char *json, uint32_t running)
{
    uint32_t version = number(json, "update"), id = number(json, "update_id");
    echofi_update_t next = *u;
    /* cancelled, or already running it (or something newer): forget */
    if (!version || !id || version <= running) memset(&next, 0, sizeof next);
    else if (id != u->id || version != u->version) {
        memset(&next, 0, sizeof next);
        next.id = id;
        next.version = version;
    }
    if (!memcmp(&next, u, sizeof next)) return 0;
    *u = next;
    return 1;
}

int echofi_update_due(echofi_update_t *u, uint32_t running, int battery_pct, int door_open, int *changed)
{
    *changed = 0;
    if (!u->id || u->version <= running) return 0;
    uint8_t state = u->state;
    if (u->tries >= ECHOFI_UPDATE_TRIES) state = ECHOFI_UPD_FAILED;
    else if (battery_pct >= 0 && battery_pct < ECHOFI_UPDATE_MIN_PCT) state = ECHOFI_UPD_BATTERY;
    if (state != u->state) u->state = state, *changed = 1;
    if (state == ECHOFI_UPD_FAILED || battery_pct < ECHOFI_UPDATE_MIN_PCT) return 0;
    return door_open == 0; /* turning the air off comes first: only with the door closed */
}

void echofi_update_started(echofi_update_t *u)
{
    u->tries++;
    u->state = ECHOFI_UPD_DOWNLOADING;
    u->why = 0;
}

void echofi_update_ended(echofi_update_t *u, int why, int aborted)
{
    if (!why) return; /* stays "downloading" until the new version boots and sees it is done */
    if (aborted) {
        if (u->tries) u->tries--;
        u->state = ECHOFI_UPD_WAITING;
        return;
    }
    u->why = (uint8_t) why;
    u->state = u->tries >= ECHOFI_UPDATE_TRIES ? ECHOFI_UPD_FAILED : ECHOFI_UPD_WAITING;
}

const char *echofi_update_state(const echofi_update_t *u)
{
    static const char *const names[] = {"", "downloading", "waiting", "battery", "failed"};
    return u->state <= ECHOFI_UPD_FAILED ? names[u->state] : "";
}
