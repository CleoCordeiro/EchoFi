#include "echofi_door.h"

#include <string.h>

enum { PH_START, PH_WAIT, PH_WIFI, PH_FETCH, PH_AIR };

void echofi_door_start(echofi_door_t *d, const echofi_cfg_t *rule, const echofi_saved_t *saved,
                       echofi_wake_t wake, int window)
{
    memset(d, 0, sizeof *d);
    d->rule = *rule;
    d->st.tries = saved->tries < rule->max_tries ? saved->tries : 0;
    d->st.recheck = saved->recheck <= ECHOFI_RECHECK_CYCLE ? saved->recheck : 0;
    d->wake = wake;
    d->crashed = saved->in_air == 1 && wake == ECHOFI_WAKE_BOOT;
    d->no_fetch = saved->in_air == 2 && wake == ECHOFI_WAKE_BOOT;
    d->phase = PH_START;
    d->raw = d->open = -1;
    d->window = window ? ECHOFI_BOOT_S : 0;
    if (wake == ECHOFI_WAKE_TIMER)
        d->door_s = rule->wait_s + d->st.tries * rule->retry_s + d->st.recheck * ECHOFI_RECHECK_S;
}

echofi_wake_t echofi_door_wake(int reason, int moved)
{
    if (reason == ECHOFI_REASON_PIN || (reason == ECHOFI_REASON_TIMER && moved)) return ECHOFI_WAKE_MAGNET;
    return reason == ECHOFI_REASON_TIMER ? ECHOFI_WAKE_TIMER : ECHOFI_WAKE_BOOT;
}

static void apply(echofi_door_t *d, echofi_decision_t dec)
{
    if (dec.act == ECHOFI_ACT_TURN_OFF_AIR) {
        d->phase = PH_WIFI;
        d->left = ECHOFI_WIFI_MAX_S;
        d->fetched = 0;
    } else {
        d->phase = PH_WAIT;
        d->left = dec.act == ECHOFI_ACT_SLEEP_TIMER ? dec.sleep_s : 0;
        d->counting = d->left;
    }
}

static void decide(echofi_door_t *d, echofi_wake_t wake)
{
    apply(d, echofi_decide(&d->rule, &d->st, wake, d->open));
}

/* The time changed in the middle of the count (a setting that arrived with the door already open). */
static void follow_new_time(echofi_door_t *d)
{
    if (d->phase != PH_WAIT || !d->left) return;
    uint32_t now = d->st.recheck ? ECHOFI_RECHECK_S : d->st.tries ? d->rule.retry_s : d->rule.wait_s;
    if (now == d->counting) return;
    d->left = now + d->left > d->counting ? now + d->left - d->counting : 1;
    d->counting = now;
}

static void start_wifi_wait(echofi_door_t *d)
{
    d->phase = PH_WIFI;
    d->left = ECHOFI_WIFI_MAX_S;
}

/* The settings were fetched (or gave no answer): turn off, unless the new time is longer. */
static void after_fetch(echofi_door_t *d)
{
    d->fetched = 1;
    if (!d->st.tries && !d->st.recheck && d->door_s < d->rule.wait_s) {
        d->phase = PH_WAIT; /* the difference is missing */
        d->left = d->rule.wait_s - d->door_s;
        d->counting = d->rule.wait_s;
    } else {
        start_wifi_wait(d);
    }
}

static void after_air(echofi_door_t *d, int ok)
{
    apply(d, echofi_after_air(&d->rule, &d->st, ok, d->open));
}

/* What the confirmed reading and the current phase lead to. */
static void advance(echofi_door_t *d, const echofi_door_in_t *in, int changed)
{
    if (d->phase == PH_START) {
        if (d->crashed) after_air(d, 0);
        else decide(d, d->no_fetch ? ECHOFI_WAKE_TIMER : d->wake); /* the time had already expired */
        d->crashed = 0;
    } else if (d->phase == PH_AIR) {
        /* wait for the response even if the door closes: the request has already gone out */
        if (in->air_result != ECHOFI_AIR_NONE || --d->left == 0) after_air(d, in->air_result == ECHOFI_AIR_OK);
    } else if (changed) {
        decide(d, ECHOFI_WAKE_MAGNET); /* closed: forget everything; opened: count from zero */
    } else if (d->phase == PH_WAIT && d->left && --d->left == 0) {
        decide(d, ECHOFI_WAKE_TIMER);
    } else if (d->phase == PH_FETCH && (in->fetched || --d->left == 0)) {
        after_fetch(d);
    }
}

/* The time expired: waits for Wi-Fi, fetches the settings and only then turns off. */
static echofi_do_t turn_off_step(echofi_door_t *d, const echofi_door_in_t *in)
{
    if (in->configured && in->can_send && !d->fetched && !d->no_fetch) {
        d->phase = PH_FETCH;
        d->left = ECHOFI_FETCH_MAX_S;
        return ECHOFI_DO_FETCH;
    }
    if (in->configured && in->can_send) {
        d->phase = PH_AIR;
        d->left = ECHOFI_AIR_MAX_S;
        return ECHOFI_DO_AIR_OFF;
    }
    if (!in->configured || --d->left == 0) after_air(d, 0);
    return ECHOFI_DO_NOTHING;
}

echofi_door_out_t echofi_door_second(echofi_door_t *d, const echofi_door_in_t *in)
{
    echofi_door_out_t out = {ECHOFI_DO_NOTHING, 0};
    if (in->touched) d->window = ECHOFI_WINDOW_S;
    else if (d->window) d->window--;

    if (in->open < 0) { /* no magnet pin: neither counts nor sleeps */
        d->raw = d->open = -1;
        return out;
    }
    /* only counts after two equal readings in a row */
    int same = in->open == d->raw;
    d->raw = in->open;
    d->door_s++;
    if (!same) return out;
    follow_new_time(d);
    int changed = d->open >= 0 && d->open != in->open;
    d->open = in->open;
    if (changed) d->door_s = 0;

    advance(d, in, changed);
    if (d->phase == PH_WIFI) {
        out.what = turn_off_step(d, in);
        if (out.what != ECHOFI_DO_NOTHING) return out;
    }
    if (d->phase == PH_WAIT && !in->keep_awake && !d->window) {
        out.what = ECHOFI_DO_SLEEP;
        /* without configuration there is nothing to do at 3 min: sleep until the magnet or the button */
        out.sleep_s = in->configured ? d->left : 0;
    }
    return out;
}

echofi_saved_t echofi_door_saved(const echofi_door_t *d)
{
    int fetching = d->phase == PH_FETCH || (d->phase == PH_START && d->no_fetch);
    echofi_saved_t s = {d->st.tries, d->phase == PH_AIR || d->crashed ? 1 : fetching ? 2 : 0, d->st.recheck};
    return s;
}
