/* When the sensor uploads and how long it waits (echofi_sync). */
#include <assert.h>
#include <stdio.h>

#include "echofi_sync.h"

/* door open and confirmed, nothing sent yet, owner set, Wi-Fi on */
static echofi_sync_in_t open_door(void)
{
    echofi_sync_in_t in = {.raw = 1, .door_open = 1, .has_owner = 1, .applied_reported = 1, .sent_door = 0, .wifi = 1};
    return in;
}

static void check(echofi_sync_t *s, echofi_sync_in_t in, int hold, int upload)
{
    echofi_sync_out_t out = echofi_sync_step(s, &in);
    assert(out.hold == hold && out.upload == upload);
}

int main(void)
{
    { /* woke up with nothing new: still looks at the cloud once */
        echofi_sync_t w = ECHOFI_SYNC_INIT;
        echofi_sync_in_t idle = open_door();
        idle.raw = idle.door_open = idle.sent_door = 0;
        check(&w, idle, 0, 0);
        idle.check_due = 1;
        check(&w, idle, 1, 1);
    }
    echofi_sync_t s = ECHOFI_SYNC_INIT;
    echofi_sync_in_t in = open_door();
    check(&s, in, 1, 1); /* a change: upload */
    in.busy = 1;
    check(&s, in, 1, 0);
    echofi_sync_done(&s, 1, 0, 0, 0);
    assert(echofi_sync_take_fresh(&s, 1) == 0); /* waits for the air conditioner */
    assert(echofi_sync_take_fresh(&s, 0) == 1 && echofi_sync_take_fresh(&s, 0) == 0);
    in.busy = 0;
    in.sent_door = 1;
    check(&s, in, 0, 0); /* nothing pending: may sleep */

    /* failure: gives up until something new */
    in = open_door();
    echofi_sync_done(&s, 0, 0, 0, 0);
    s.seen = 4; /* same door and turn-off as the last step */
    check(&s, in, 0, 0);
    in.off_pending = 1;
    check(&s, in, 1, 1);

    /* cut by the turn-off: does not give up; a failed fetch doesn't either */
    echofi_sync_done(&s, 0, 1, 0, 0);
    echofi_sync_done(&s, 0, 0, 1, 0);
    check(&s, in, 1, 1);

    /* only the confirmation missing: leaves it for the next wake-up */
    echofi_sync_done(&s, 1, 0, 0, 1);
    check(&s, in, 0, 0);
    echofi_sync_settings_applied(&s);
    check(&s, in, 1, 1);
    echofi_sync_start_failed(&s);
    check(&s, in, 0, 0);

    /* without Wi-Fi it waits ECHOFI_CLOUD_HOLD_S; the air conditioner talking doesn't count */
    echofi_sync_t w = ECHOFI_SYNC_INIT;
    in = open_door();
    in.wifi = 0;
    for (int i = 0; i < ECHOFI_CLOUD_HOLD_S; i++) check(&w, in, 1, 0);
    in.air_busy = 1;
    check(&w, in, 1, 0);
    in.air_busy = 0;
    check(&w, in, 0, 0);

    /* periodic check with nothing new, no owner, fetch in progress */
    in = open_door();
    in.quiet_recheck = 1;
    check(&w, in, 0, 0);
    in = open_door();
    in.has_owner = 0;
    check(&w, in, 0, 0);
    in.fetching = 1;
    check(&w, in, 1, 0);

    puts("test_sync: ok");
    return 0;
}
