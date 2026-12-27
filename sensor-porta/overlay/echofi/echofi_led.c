#include "echofi_led.h"

#define TAP 3      /* 0,3 s aceso */
#define CONFIRM 8  /* 0,8 s aceso */
#define GAP 3      /* 0,3 s apagado antes, para se distinguir das piscadas da configuração */
#define BLINK 5    /* 0,5 s aceso, 0,5 s apagado */

void echofi_led_confirm(echofi_led_t *l) { l->confirm = GAP + CONFIRM; }

void echofi_led_blink(echofi_led_t *l) { l->tap = TAP; }

int echofi_led_step(echofi_led_t *l, int config, int down, int door)
{
    if (down && !l->down && !config) l->tap = TAP;
    int d = door + 1; /* 0 = sem pino */
    if (d && d == l->door_raw && d != l->door) { /* dois passos iguais: não é repique */
        if (l->door && !config) l->tap = TAP;
        l->door = d;
    }
    l->door_raw = d;
    l->down = down;
    int phase = l->phase;
    l->phase = config ? (l->phase + 1) % (2 * BLINK) : 0;
    if (l->confirm) return l->confirm-- <= CONFIRM;
    if (config) {
        l->tap = 0;
        return phase < BLINK;
    }
    if (l->tap) {
        l->tap--;
        return 1;
    }
    return 0;
}
