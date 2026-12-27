/* Botão ainda sem pino conhecido: acha qual pino foi segurado, comparando os níveis com o repouso.
 * Um passo por segundo; não conhece o hardware (testado no PC em host/test_hold.c). */
#ifndef ECHOFI_HOLD_H
#define ECHOFI_HOLD_H
#include <stdint.h>

#define ECHOFI_HOLD_S 5 /* segundos seguidos */

typedef struct {
    uint32_t rest;  /* níveis em repouso, da primeira leitura */
    uint8_t n[32];  /* segundos seguidos fora do repouso; para de contar ao disparar */
    uint8_t armed;
    uint8_t pending; /* algum pino está no meio da contagem */
} echofi_hold_t;

/* Zere a estrutura para recomeçar (a próxima leitura vira o repouso). mask = pinos a olhar.
 * Devolve o pino que completou ECHOFI_HOLD_S segundos agora, uma vez por aperto, ou -1. */
int echofi_hold_step(echofi_hold_t *h, uint32_t mask, uint32_t level);

/* Botão preso não conta: se o sensor acordou pelo relógio já com ele apertado, vale como solto até
 * ser solto de verdade (senão cada conferência abriria o Bluetooth). Chamar a cada leitura;
 * *stale começa em -1. down: 1 apertado, 0 solto. Devolve o que vale. */
int echofi_hold_filter(int *stale, int timer_wake, int down);
#endif
