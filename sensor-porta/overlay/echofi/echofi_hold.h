/* Button with no known pin yet: finds which pin was held, comparing the levels with the resting
 * ones. One step per second; knows nothing about the hardware (tested on the PC in
 * host/test_hold.c). */
#ifndef ECHOFI_HOLD_H
#define ECHOFI_HOLD_H
#include <stdint.h>

#define ECHOFI_HOLD_S 5 /* consecutive seconds */

typedef struct {
    uint32_t rest;  /* resting levels, from the first reading */
    uint8_t n[32];  /* consecutive seconds away from rest; stops counting when it fires */
    uint8_t armed;
    uint8_t pending; /* some pin is in the middle of the count */
} echofi_hold_t;

/* Zero the structure to start over (the next reading becomes the rest). mask = pins to watch.
 * Returns the pin that just completed ECHOFI_HOLD_S seconds, once per press, or -1. */
int echofi_hold_step(echofi_hold_t *h, uint32_t mask, uint32_t level);

/* A stuck button doesn't count: if the sensor woke by timer with it already pressed, it counts as
 * released until actually released (otherwise every check would open Bluetooth). Call on every
 * reading; *stale starts at -1. down: 1 pressed, 0 released. Returns what counts. */
int echofi_hold_filter(int *stale, int timer_wake, int down);
#endif
