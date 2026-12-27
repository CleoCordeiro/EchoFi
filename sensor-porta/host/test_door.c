/* Porta + regra, segundo a segundo, com deep sleep simulado. */
#include <stdio.h>
#include <string.h>

#include "echofi_door.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static echofi_cfg_t rule;
static echofi_door_t d;
static echofi_door_in_t in;
static echofi_saved_t flash;
static echofi_door_out_t out;

static void boot(echofi_wake_t w, int window)
{
    echofi_door_start(&d, &rule, &flash, w, window);
    in = (echofi_door_in_t){.open = in.open, .configured = 1, .can_send = 1, .air_result = ECHOFI_AIR_NONE};
}

static int auto_fetch = 1; /* a busca responde no passo seguinte, sem nada novo */

static echofi_do_t sec(void)
{
    out = echofi_door_second(&d, &in);
    in.touched = 0;
    in.fetched = 0;
    if (auto_fetch && out.what == ECHOFI_DO_FETCH) {
        in.fetched = 1;
        out = echofi_door_second(&d, &in);
        in.fetched = 0;
        d.door_s--; /* os testes contam como um passo só */
        if (d.window) d.window++;
    }
    flash = echofi_door_saved(&d);
    return out.what;
}

/* anda até algo acontecer; devolve quantos segundos levou (max+1 = nada aconteceu) */
static int run(int max)
{
    int n = 0;
    while (n < max) {
        n++;
        if (sec() != ECHOFI_DO_NOTHING) return n;
    }
    return max + 1;
}

static void fresh(int open)
{
    memset(&flash, 0, sizeof flash);
    in.open = open;
}

int main(void)
{
    echofi_cfg_defaults(&rule);

    /* abriu: acorda, confirma em 2 s e dorme 180; acorda pelo timer e manda desligar */
    fresh(1);
    boot(ECHOFI_WAKE_MAGNET, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 180);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF && flash.in_air == 1 && d.door_s >= 180);
    CHECK(run(3) == 4); /* esperando a resposta: um pedido só */
    in.air_result = ECHOFI_AIR_OK;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == ECHOFI_RECHECK_S && flash.tries == 0 && flash.in_air == 0);
    CHECK(flash.recheck == 1);

    /* porta segue aberta: confere a cada 10 min, sem parar; a contagem dá a volta */
    for (int k = 1; k <= 14; k++) {
        boot(ECHOFI_WAKE_TIMER, 0);
        CHECK(flash.recheck == (k - 1) % ECHOFI_RECHECK_CYCLE + 1);
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF);
        in.air_result = k % 3 ? ECHOFI_AIR_OK : ECHOFI_AIR_FAIL; /* falhou: sem tentativas seguidas */
        CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == ECHOFI_RECHECK_S && flash.tries == 0);
    }
    /* o ímã acorda no meio e a porta está fechada: acabaram as conferências */
    in.open = 0;
    boot(ECHOFI_WAKE_MAGNET, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0 && flash.recheck == 0);
    /* fechou e abriu de novo: recomeça pela espera normal */
    in.open = 1;
    boot(ECHOFI_WAKE_MAGNET, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 180 && flash.recheck == 0);

    /* toque no botão acorda como o ímã: recomeça a espera, não cancela o desligamento */
    for (int k = 0; k < 2; k++) {
        boot(ECHOFI_WAKE_MAGNET, 0); /* durante a espera (e, na 2ª volta, nas conferências) */
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 180);
        boot(ECHOFI_WAKE_TIMER, 0);
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF);
        in.air_result = ECHOFI_AIR_OK;
        CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == ECHOFI_RECHECK_S);
    }

    /* acordado durante a conferência marcada: o ajuste da espera não mexe nos 10 min */
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2);
    in.air_result = ECHOFI_AIR_OK;
    in.keep_awake = 1;
    CHECK(sec() == ECHOFI_DO_NOTHING);
    in.air_result = ECHOFI_AIR_NONE;
    d.rule.wait_s = 60;
    in.keep_awake = 0;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s > ECHOFI_RECHECK_S - 5);

    /* fechou antes dos 3 min: volta a dormir sem mexer no ar, mesmo se o timer acordar junto */
    fresh(0);
    boot(ECHOFI_WAKE_MAGNET, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0);

    /* três falhas: 60 s, 60 s e depois só a conferência de 10 min (tries passa pela flash) */
    fresh(1);
    for (int k = 1; k <= 3; k++) {
        boot(ECHOFI_WAKE_TIMER, 0);
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF);
        in.air_result = ECHOFI_AIR_FAIL;
        CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == (k < 3 ? 60u : (uint32_t) ECHOFI_RECHECK_S) &&
              flash.tries == (k < 3 ? k : 0));
    }

    /* sem Wi-Fi: espera 30 s e conta como falha, sem pedido ao ar */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    in.can_send = 0;
    int n = run(60);
    CHECK(n >= 30 && n <= 32 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 60 && flash.tries == 1);

    /* fechou enquanto esperava o Wi-Fi: cancela */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    in.can_send = 0;
    CHECK(run(5) == 6);
    in.open = 0;
    in.can_send = 1;
    n = run(5);
    /* a 1ª leitura fechada ainda não vale, mas também não pode mandar o pedido */
    CHECK(n == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0);

    /* ar nunca responde: limite e nova tentativa */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2);
    n = run(200);
    CHECK(n == ECHOFI_AIR_MAX_S && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 60);

    /* porta fecha com o pedido em andamento: só dorme depois da resposta */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2);
    in.open = 0;
    CHECK(run(5) == 6);
    in.air_result = ECHOFI_AIR_FAIL;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == 0 && flash.tries == 0);

    /* reiniciou (travou) no meio do pedido: conta falha, no máximo 3 vezes */
    fresh(1);
    for (int k = 1; k <= 3; k++) {
        boot(ECHOFI_WAKE_TIMER, 0);
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF && flash.in_air);
        boot(ECHOFI_WAKE_BOOT, 0);
        CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == (k < 3 ? 60u : (uint32_t) ECHOFI_RECHECK_S));
    }

    /* ligou com as pilhas, porta aberta: 2 min acordado e dorme só o que falta */
    fresh(1);
    boot(ECHOFI_WAKE_BOOT, 1);
    CHECK(run(400) == ECHOFI_BOOT_S && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 180 - (ECHOFI_BOOT_S - 2));

    /* com a página em uso fica acordado, e a regra vale assim mesmo */
    fresh(1);
    boot(ECHOFI_WAKE_BOOT, 1);
    in.touched = 1;
    CHECK(run(400) == 182 && out.what == ECHOFI_DO_AIR_OFF);
    in.air_result = ECHOFI_AIR_OK;
    CHECK(sec() == ECHOFI_DO_NOTHING);
    in.air_result = ECHOFI_AIR_NONE;
    CHECK(run(600) == ECHOFI_WINDOW_S + 1 - 183 && out.what == ECHOFI_DO_SLEEP &&
          out.sleep_s == ECHOFI_RECHECK_S - (ECHOFI_WINDOW_S + 1 - 183));

    /* ligou fechada e abriu dentro da janela */
    fresh(0);
    boot(ECHOFI_WAKE_BOOT, 1);
    CHECK(run(50) == 51);
    in.open = 1;
    CHECK(run(200) == ECHOFI_BOOT_S - 50 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 180 - (ECHOFI_BOOT_S - 52));

    /* usar a página segura acordado; teste/Bluetooth/atualização também */
    fresh(0);
    boot(ECHOFI_WAKE_MAGNET, 0);
    in.touched = 1;
    CHECK(run(ECHOFI_WINDOW_S - 1) == ECHOFI_WINDOW_S);
    CHECK(run(5) <= 2 && out.what == ECHOFI_DO_SLEEP);
    boot(ECHOFI_WAKE_MAGNET, 0);
    in.keep_awake = 1;
    CHECK(run(50) == 51);

    /* porta fechada, acordou pelo relógio de 12 h: não manda nada e volta a dormir */
    fresh(0);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0 && flash.tries == 0);

    /* sem configurar: dorme sem timer (só ímã ou botão) e não manda nada */
    fresh(1);
    boot(ECHOFI_WAKE_MAGNET, 0);
    in.configured = 0;
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0);
    fresh(1);
    boot(ECHOFI_WAKE_BOOT, 1);
    in.configured = 0;
    CHECK(run(500) == ECHOFI_BOOT_S && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0);

    /* a porta mudou entre decidir dormir e o sono: o despertar de 1 s não é prazo vencido */
    CHECK(echofi_door_wake(4, 0) == ECHOFI_WAKE_TIMER && echofi_door_wake(3, 0) == ECHOFI_WAKE_MAGNET);
    CHECK(echofi_door_wake(0, 0) == ECHOFI_WAKE_BOOT && echofi_door_wake(1, 1) == ECHOFI_WAKE_BOOT);
    CHECK(echofi_door_wake(4, 1) == ECHOFI_WAKE_MAGNET);
    fresh(1);
    boot(echofi_door_wake(4, 1), 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == rule.wait_s);

    /* sem pino do ímã: não dorme */
    fresh(-1);
    boot(ECHOFI_WAKE_BOOT, 0);
    CHECK(run(2000) == 2001 && d.open == -1);

    /* repique do ímã: leituras alternadas nunca decidem */
    fresh(1);
    boot(ECHOFI_WAKE_MAGNET, 0);
    for (int k = 0; k < 20; k++) {
        in.open = k & 1;
        CHECK(sec() == ECHOFI_DO_NOTHING);
    }

    /* ajuste chega com a porta já aberta e a contagem em curso: vale nesta mesma abertura */
    fresh(1);
    boot(ECHOFI_WAKE_MAGNET, 0);
    in.keep_awake = 1;
    CHECK(run(10) == 11);
    d.rule.wait_s = 60;
    in.keep_awake = 0;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s > 40 && out.sleep_s < 60);
    in.keep_awake = 1;
    d.rule.wait_s = 600;
    CHECK(sec() == ECHOFI_DO_NOTHING);
    in.keep_awake = 0;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s > 570 && out.sleep_s < 600);
    in.keep_awake = 1;
    d.rule.wait_s = 30; /* já passou de metade: nunca vira 0 (0 = dormir sem timer) */
    for (int k = 0; k < 40 && d.left > 5; k++) sec();
    d.rule.wait_s = 600;
    sec();
    d.rule.wait_s = 30;
    CHECK(sec() == ECHOFI_DO_NOTHING && d.left >= 1);

    /* venceu o tempo: busca a automação antes de desligar */
    auto_fetch = 0;
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH && flash.in_air == 2);
    CHECK(run(3) == 4);
    in.fetched = 1;
    CHECK(sec() == ECHOFI_DO_AIR_OFF && flash.in_air == 1);

    /* sem resposta: desliga com o que está gravado */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH);
    CHECK(run(30) == ECHOFI_FETCH_MAX_S && out.what == ECHOFI_DO_AIR_OFF);

    /* cada nova tentativa e cada conferência buscam de novo */
    in.air_result = ECHOFI_AIR_FAIL;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s == 60);
    in.air_result = ECHOFI_AIR_NONE;
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH);

    /* a automação nova espera mais: dorme o que falta e busca de novo quando vencer */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH);
    d.rule.wait_s = 600;
    in.fetched = 1;
    CHECK(sec() == ECHOFI_DO_SLEEP && out.sleep_s > 410 && out.sleep_s <= 420);

    /* fechou durante a busca: não desliga */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH);
    in.open = 0;
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_SLEEP && out.sleep_s == 0 && flash.in_air == 0);

    /* reiniciou no meio da busca: desliga direto, sem buscar */
    fresh(1);
    boot(ECHOFI_WAKE_TIMER, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_FETCH);
    boot(ECHOFI_WAKE_BOOT, 0);
    CHECK(run(5) == 2 && out.what == ECHOFI_DO_AIR_OFF);

    printf(fails ? "test_door: %d falha(s)\n" : "test_door: ok\n", fails);
    return fails != 0;
}
