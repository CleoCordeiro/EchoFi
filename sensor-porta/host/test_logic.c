/* Testes da decisão (sem rede). */
#include <stdio.h>

#include "echofi_logic.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

int main(void)
{
    echofi_cfg_t c;
    echofi_state_t st = {0};
    echofi_decision_t d;
    echofi_cfg_defaults(&c);
    CHECK(c.wait_s == 180 && c.retry_s == 60 && c.max_tries == 3);

    /* abriu: conta 3 min */
    d = echofi_decide(&c, &st, ECHOFI_WAKE_MAGNET, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 180);
    /* o timer disparou e a porta segue aberta: vai ao ar */
    d = echofi_decide(&c, &st, ECHOFI_WAKE_TIMER, 1);
    CHECK(d.act == ECHOFI_ACT_TURN_OFF_AIR);
    /* desligou e a porta segue aberta: volta a olhar em 10 min */
    d = echofi_after_air(&c, &st, 1, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 600 && st.recheck == 1);

    /* fechou antes dos 3 min */
    d = echofi_decide(&c, &st, ECHOFI_WAKE_MAGNET, 0);
    CHECK(d.act == ECHOFI_ACT_SLEEP_MAGNET);
    /* timer acordou mas a porta já fechou (corrida): não mexe no ar */
    d = echofi_decide(&c, &st, ECHOFI_WAKE_TIMER, 0);
    CHECK(d.act == ECHOFI_ACT_SLEEP_MAGNET);

    /* ar sem resposta: 3 tentativas, 60 s entre elas, depois desiste */
    st.tries = st.recheck = 0;
    d = echofi_after_air(&c, &st, 0, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 60 && st.tries == 1);
    d = echofi_after_air(&c, &st, 0, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 60 && st.tries == 2);
    d = echofi_after_air(&c, &st, 0, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 600 && st.tries == 0 && st.recheck == 1);
    d = echofi_after_air(&c, &st, 0, 1); /* conferência que falha: uma só */
    CHECK(d.sleep_s == 600 && st.recheck == 2);
    d = echofi_decide(&c, &st, ECHOFI_WAKE_MAGNET, 0);
    CHECK(d.act == ECHOFI_ACT_SLEEP_MAGNET && st.recheck == 0);
    /* a porta fechou durante a tentativa */
    st.tries = 1;
    d = echofi_after_air(&c, &st, 0, 0);
    CHECK(d.act == ECHOFI_ACT_SLEEP_MAGNET && st.tries == 0);

    /* ligou (pilha nova) com a porta aberta: também conta */
    d = echofi_decide(&c, &st, ECHOFI_WAKE_BOOT, 1);
    CHECK(d.act == ECHOFI_ACT_SLEEP_TIMER && d.sleep_s == 180);
    d = echofi_decide(&c, &st, ECHOFI_WAKE_BOOT, 0);
    CHECK(d.act == ECHOFI_ACT_SLEEP_MAGNET);

    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
