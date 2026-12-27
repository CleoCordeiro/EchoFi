#include "echofi_sync.h"

void echofi_sync_done(echofi_sync_t *s, int ok, int aborted, int fetch_only, int confirmation_only)
{
    if (ok) s->fresh = 1;
    if (fetch_only) return; /* doesn't touch what is pending upload */
    /* only the confirmation didn't get in: try on the next wake-up */
    if (ok && confirmation_only) s->gave_up = 1;
    else if (!ok && !aborted) s->gave_up = 1;
}

int echofi_sync_take_fresh(echofi_sync_t *s, int air_busy)
{
    if (!s->fresh || air_busy) return 0;
    s->fresh = 0;
    return 1;
}

void echofi_sync_settings_applied(echofi_sync_t *s) { s->waited = s->gave_up = 0; }

void echofi_sync_start_failed(echofi_sync_t *s) { s->gave_up = 1; }

echofi_sync_out_t echofi_sync_step(echofi_sync_t *s, const echofi_sync_in_t *in)
{
    const echofi_sync_out_t sleep = {0, 0}, hold = {1, 0}, upload = {1, 1};
    /* don't start an upload that the turn-off, right after, would cut */
    if (in->fetching) return hold;
    if (!in->has_owner) return in->busy ? hold : sleep;
    /* periodic check with nothing new: nothing goes to the cloud. An old pending item only every 1 h. */
    if (!in->busy && in->quiet_recheck && in->raw == 1 && in->applied_reported) return sleep;
    int what = in->raw * 4 + in->off_pending;
    if (what != s->seen) { /* something new (door or turn-off): try again */
        s->seen = what;
        s->waited = s->gave_up = 0;
    }
    int pending = in->check_due || in->off_pending || !in->applied_reported || (in->raw >= 0 && in->raw != in->sent_door);
    if (in->busy) return hold;
    if (!pending) {
        s->waited = s->gave_up = 0;
        return sleep;
    }
    if (in->air_busy) return hold; /* conversation with the air conditioner: doesn't count as waiting */
    if (s->gave_up || ++s->waited > ECHOFI_CLOUD_HOLD_S) return sleep;
    /* only with a confirmed reading */
    return in->wifi && in->door_open >= 0 && in->door_open == in->raw ? upload : hold;
}
