/* Teste do LED (sem hardware). */
#include <stdio.h>
#include <string.h>

#include "echofi_led.h"

static int fails;

/* Roda n passos e devolve o desenho: '#' aceso, '.' apagado. */
static int g_door = -1;

static void run(echofi_led_t *l, int config, int down, int n, const char *want, const char *name)
{
    char got[64] = "";
    for (int i = 0; i < n; i++) got[i] = echofi_led_step(l, config, down, g_door) ? '#' : '.';
    if (strcmp(got, want)) {
        printf("FALHOU %s: %s (esperado %s)\n", name, got, want);
        fails++;
    }
}

int main(void)
{
    echofi_led_t l = {0};
    run(&l, 0, 0, 5, ".....", "parado");
    run(&l, 0, 1, 1, "#", "toque");
    run(&l, 0, 0, 5, "##...", "toque solto");
    run(&l, 0, 1, 8, "###.....", "segurado pisca uma vez");
    run(&l, 1, 1, 20, "#####.....#####.....", "configuracao");
    run(&l, 0, 0, 3, "...", "saiu da configuracao");
    echofi_led_confirm(&l);
    run(&l, 0, 0, 13, "...########..", "confirmacao");
    echofi_led_confirm(&l);
    run(&l, 1, 0, 16, "...############.", "confirmacao na configuracao");
    echofi_led_t p = {0};
    g_door = 0;
    run(&p, 0, 0, 4, "....", "primeira leitura nao pisca");
    g_door = 1;
    run(&p, 0, 0, 6, ".###..", "abriu");
    g_door = 0;
    run(&p, 0, 0, 1, ".", "repique");
    g_door = 1;
    run(&p, 0, 0, 3, "...", "voltou antes de firmar");
    g_door = 0;
    run(&p, 0, 0, 6, ".###..", "fechou");
    echofi_led_t w = {0};
    echofi_led_blink(&w);
    run(&w, 0, 0, 5, "###..", "acordou pelo ima");
    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
