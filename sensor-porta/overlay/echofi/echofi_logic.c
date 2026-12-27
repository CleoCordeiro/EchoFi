#include "echofi_logic.h"

void echofi_cfg_defaults(echofi_cfg_t *c)
{
    c->wait_s = 180;
    c->retry_s = 60;
    c->max_tries = 3;
}

static echofi_decision_t sleep_magnet(void)
{
    echofi_decision_t d = {ECHOFI_ACT_SLEEP_MAGNET, 0};
    return d;
}

echofi_decision_t echofi_decide(const echofi_cfg_t *c, echofi_state_t *st,
                                echofi_wake_t wake, int door_open)
{
    if (!door_open) { /* closed: nothing to do, reset the count */
        st->tries = st->recheck = 0;
        return sleep_magnet();
    }
    if (wake == ECHOFI_WAKE_TIMER) {
        /* the timer only exists because the door had been open for wait_s (or it is a new attempt) */
        return (echofi_decision_t){ECHOFI_ACT_TURN_OFF_AIR, 0};
    }
    /* just opened (magnet) or powered on already open (boot): start counting */
    st->tries = st->recheck = 0;
    return (echofi_decision_t){ECHOFI_ACT_SLEEP_TIMER, c->wait_s};
}

echofi_decision_t echofi_after_air(const echofi_cfg_t *c, echofi_state_t *st,
                                   int air_result, int door_open)
{
    if (!door_open) {
        st->tries = st->recheck = 0;
        return sleep_magnet();
    }
    if (air_result || st->recheck || ++st->tries >= c->max_tries) {
        /* solved, or gave up on the consecutive attempts: look again later */
        st->tries = 0;
        st->recheck = (uint8_t) (st->recheck % ECHOFI_RECHECK_CYCLE + 1);
        return (echofi_decision_t){ECHOFI_ACT_SLEEP_TIMER, ECHOFI_RECHECK_S};
    }
    return (echofi_decision_t){ECHOFI_ACT_SLEEP_TIMER, c->retry_s};
}
