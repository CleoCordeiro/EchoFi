/* Door: joins the magnet reading with the echofi_logic rule, one step per second. Knows nothing
 * about pins, Wi-Fi or flash (tested on the PC in host/test_door.c). The count is the same awake or
 * asleep: when sleeping, the timer takes what is left. */
#ifndef ECHOFI_DOOR_H
#define ECHOFI_DOOR_H
#include <stdint.h>

#include "echofi_logic.h"

/* g_rebootReason, as OpenBeken reports it (the other values are crashes and resets). */
#define ECHOFI_REASON_POWER_ON 0
#define ECHOFI_REASON_RESTART 1 /* restart requested by software */
#define ECHOFI_REASON_PIN 3     /* woken from deep sleep by the magnet or the button */
#define ECHOFI_REASON_TIMER 4   /* woken from deep sleep by the timer */

#define ECHOFI_BOOT_S 120    /* awake after power-on */
#define ECHOFI_WINDOW_S 300  /* awake after using the page */
#define ECHOFI_WIFI_MAX_S 30 /* wait for Wi-Fi before counting as a failure */
#define ECHOFI_AIR_MAX_S 120 /* maximum time of the request to the air conditioner */
#define ECHOFI_FETCH_MAX_S 15 /* wait for the automation from Firebase; after that the stored one applies */

/* What survives deep sleep (the driver writes it to flash when it changes). */
typedef struct {
    uint8_t tries;
    uint8_t in_air; /* 1 = request to the air conditioner in progress; if it restarts like this,
                     * counts as a failure. 2 = fetching the automation; if it restarts like this,
                     * turns off without fetching */
    uint8_t recheck; /* echofi_state_t.recheck */
} echofi_saved_t;

typedef enum { ECHOFI_AIR_NONE = -1, ECHOFI_AIR_FAIL = 0, ECHOFI_AIR_OK = 1 } echofi_air_result_t;

typedef struct {
    int open;       /* raw pin reading: 1 open, 0 closed, -1 no pin */
    int configured; /* a di is chosen and there is a certificate */
    int can_send;   /* Wi-Fi connected and no other conversation with the air conditioner */
    int keep_awake; /* test, update or Bluetooth in progress */
    int touched;    /* the page was used since the last step */
    int air_result; /* echofi_air_result_t */
    int fetched;    /* the fetch requested by DO_FETCH finished, with or without success */
} echofi_door_in_t;

/* DO_FETCH: the time expired; fetch the latest automation before turning the air off. */
typedef enum { ECHOFI_DO_NOTHING, ECHOFI_DO_SLEEP, ECHOFI_DO_AIR_OFF, ECHOFI_DO_FETCH } echofi_do_t;

typedef struct {
    echofi_do_t what;
    uint32_t sleep_s; /* DO_SLEEP: 0 = only the magnet or the button wakes it */
} echofi_door_out_t;

typedef struct {
    echofi_cfg_t rule;
    echofi_state_t st;
    echofi_wake_t wake;
    int crashed;     /* restarted in the middle of a request to the air conditioner */
    int no_fetch;    /* restarted in the middle of a fetch: don't fetch in this boot */
    int fetched;     /* already fetched for the turn-off in progress */
    int phase;
    int raw;         /* last raw reading */
    int open;        /* confirmed reading: 1, 0 or -1 */
    uint32_t left;   /* WAIT: seconds left (0 = nothing scheduled); WIFI/AIR: limit */
    uint32_t window; /* seconds it still stays awake to be configured */
    uint32_t door_s; /* how long it has been like this (estimated after sleeping) */
    uint32_t counting; /* WAIT: the rule time the count started with */
} echofi_door_t;

/* Wake-up reason for the rule. reason = g_rebootReason (ECHOFI_REASON_*). moved = the door
 * changed between the decision to sleep and the sleep, and the sensor set 1 s on the timer only to
 * reevaluate: counts as a magnet change, never as an expired deadline. */
echofi_wake_t echofi_door_wake(int reason, int moved);

/* window: 1 = powered on or restarted on request, stays awake for ECHOFI_BOOT_S. */
void echofi_door_start(echofi_door_t *d, const echofi_cfg_t *rule, const echofi_saved_t *saved,
                       echofi_wake_t wake, int window);

echofi_door_out_t echofi_door_second(echofi_door_t *d, const echofi_door_in_t *in);

/* State to store in flash. */
echofi_saved_t echofi_door_saved(const echofi_door_t *d);

#endif
