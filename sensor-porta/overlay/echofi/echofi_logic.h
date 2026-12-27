/* Sensor decision, no I/O: given the wake-up reason and the door state, says what to do. Kept pure
 * on purpose so it can be tested on the PC.
 * Rule: door open for 3 CONSECUTIVE minutes (configurable) -> turn the air conditioner off. Closing
 * the door cancels (the following deep sleep replaces the timer); opening again restarts the count.
 * If the air conditioner doesn't answer, try again every retry_s, up to max_tries times. While the
 * door stays open, after turning it off or giving up, the sensor wakes every ECHOFI_RECHECK_S to
 * check whether someone turned the unit on (one attempt at a time) and turns it off if so. Closing
 * the door ends the checks. */
#ifndef ECHOFI_LOGIC_H
#define ECHOFI_LOGIC_H

#include <stdint.h>

#define ECHOFI_RECHECK_S 600   /* periodic check with the door open */
#define ECHOFI_RECHECK_CYCLE 6 /* the count goes back to 1 after this (1 h) */

typedef enum {
    ECHOFI_WAKE_BOOT = 0,   /* power/reset/new battery */
    ECHOFI_WAKE_MAGNET = 1, /* the magnet changed state */
    ECHOFI_WAKE_TIMER = 2   /* the deep sleep timer fired */
} echofi_wake_t;

typedef enum {
    ECHOFI_ACT_SLEEP_MAGNET = 0, /* sleep waiting only for the magnet (no timer) */
    ECHOFI_ACT_SLEEP_TIMER = 1,  /* sleep with a timer of sleep_s (and the magnet also wakes) */
    ECHOFI_ACT_TURN_OFF_AIR = 2  /* turn Wi-Fi on, read the air conditioner and turn it off if on */
} echofi_act_t;

typedef struct {
    uint32_t wait_s;    /* how long the door is open before turning off (180) */
    uint32_t retry_s;   /* wait between attempts if the air conditioner doesn't answer (60) */
    uint8_t max_tries;  /* total attempts (3) */
} echofi_cfg_t;

typedef struct {
    uint8_t tries;      /* attempts already made in this opening; keep in flash between sleeps */
    uint8_t recheck;    /* 0 = not yet; 1..ECHOFI_RECHECK_CYCLE = number of the scheduled check; same */
} echofi_state_t;

typedef struct {
    echofi_act_t act;
    uint32_t sleep_s;   /* only for ACT_SLEEP_TIMER */
} echofi_decision_t;

void echofi_cfg_defaults(echofi_cfg_t *c);

/* door_open: 1 open, 0 closed. Updates st. */
echofi_decision_t echofi_decide(const echofi_cfg_t *c, echofi_state_t *st,
                                echofi_wake_t wake, int door_open);

/* After ACT_TURN_OFF_AIR: air_result 1 = turned off or was already off, 0 = could not talk to the
 * air conditioner. */
echofi_decision_t echofi_after_air(const echofi_cfg_t *c, echofi_state_t *st,
                                   int air_result, int door_open);

#endif
