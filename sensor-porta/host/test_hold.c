/* Descoberta do pino do botão pelo aperto longo. */
#include <stdio.h>
#include <string.h>

#include "echofi_hold.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

#define MASK 0x15F3C3C3u
#define P(n) (1u << (n))
static echofi_hold_t h;

/* n segundos no nível dado; devolve o último disparo e conta quantos houve */
static int run(uint32_t mask, uint32_t level, int n, int *count)
{
    int hit = -1;
    *count = 0;
    for (int i = 0; i < n; i++) {
        int r = echofi_hold_step(&h, mask, level);
        if (r >= 0) {
            hit = r;
            (*count)++;
        }
    }
    return hit;
}

int main(void)
{
    int c;
    const uint32_t up = MASK & ~P(20); /* repouso: tudo alto, menos o P20 */

    CHECK(run(MASK, up, 60, &c) == -1 && c == 0);
    CHECK(run(MASK, up & ~P(7), 4, &c) == -1 && h.pending); /* 4 s: ainda não */
    CHECK(run(MASK, up & ~P(7), 1, &c) == 7 && !h.pending);
    CHECK(run(MASK, up & ~P(7), 300, &c) == -1); /* preso: dispara uma vez só */
    CHECK(run(MASK, up, 1, &c) == -1);
    CHECK(run(MASK, up & ~P(7), 5, &c) == 7 && c == 1); /* soltou e apertou de novo */
    run(MASK, up, 1, &c);

    for (int k = 0; k < 30; k++) CHECK(run(MASK, k & 1 ? up : up & ~P(8), 3, &c) == -1); /* toques curtos */
    run(MASK, up, 1, &c);
    CHECK(run(MASK, up | P(20), 5, &c) == 20); /* botão que sobe o nível */
    run(MASK, up, 1, &c);
    CHECK(run(MASK, up & ~P(10), 20, &c) == -1); /* pino fora da máscara (serial) */
    CHECK(run(MASK & ~P(7), up & ~P(7), 20, &c) == -1); /* pino do ímã, tirado da máscara */

    memset(&h, 0, sizeof h); /* já apertado ao começar: vira o repouso, não dispara */
    CHECK(run(MASK, up & ~P(9), 30, &c) == -1);
    CHECK(run(MASK, up & ~P(9) & ~P(28), 5, &c) == 28);

    /* botão preso: acordou pelo relógio já apertado, só vale depois de soltar */
    int stale = -1;
    CHECK(echofi_hold_filter(&stale, 1, 1) == 0 && echofi_hold_filter(&stale, 1, 1) == 0);
    CHECK(echofi_hold_filter(&stale, 1, 0) == 0 && echofi_hold_filter(&stale, 1, 1) == 1);
    stale = -1; /* acordou pelo próprio botão (ou ligou) com ele apertado: conta */
    CHECK(echofi_hold_filter(&stale, 0, 1) == 1);
    stale = -1; /* apertado depois de acordar pelo relógio: conta */
    CHECK(echofi_hold_filter(&stale, 1, 0) == 0 && echofi_hold_filter(&stale, 1, 1) == 1);

    printf(fails ? "test_hold: %d falha(s)\n" : "test_hold: ok\n", fails);
    return fails != 0;
}
