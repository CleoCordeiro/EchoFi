#include "echofi_hold.h"

int echofi_hold_step(echofi_hold_t *h, uint32_t mask, uint32_t level)
{
    int hit = -1;
    h->pending = 0;
    if (!h->armed) {
        h->rest = level;
        h->armed = 1;
        return -1;
    }
    for (int i = 0; i < 32; i++) {
        if (!((mask >> i) & 1) || !(((level ^ h->rest) >> i) & 1)) {
            h->n[i] = 0;
            continue;
        }
        if (h->n[i] >= ECHOFI_HOLD_S) continue; /* already fired: wait for release */
        if (++h->n[i] < ECHOFI_HOLD_S) h->pending = 1;
        else if (hit < 0) hit = i;
    }
    return hit;
}

int echofi_hold_filter(int *stale, int timer_wake, int down)
{
    if (*stale < 0) *stale = timer_wake && down;
    if (!down) *stale = 0;
    return down && !*stale;
}
