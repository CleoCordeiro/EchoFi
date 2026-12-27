#include "echofi_logic.h"

void echofi_cfg_defaults(echofi_cfg_t *c)
{
    c->wait_s = 180;
    c->retry_s = 60;
    c->max_tries = 3;
}

static echofi_decision_t sleep_magnet(void)
{
    echofi_decision_t d = {ECHOFI_ACT_SLEEP_MAGNET, 0};
    return d;
}

echofi_decision_t echofi_decide(const echofi_cfg_t *c, echofi_state_t *st,
                                echofi_wake_t wake, int door_open)
{
    if (!door_open) { /* fechada: nada a fazer, zera a contagem */
        st->tries = 0;
        return sleep_magnet();
    }
    if (wake == ECHOFI_WAKE_TIMER) {
        /* o timer só existe porque a porta estava aberta há wait_s (ou é uma nova tentativa) */
        return (echofi_decision_t){ECHOFI_ACT_TURN_OFF_AIR, 0};
    }
    /* abriu agora (ímã) ou ligou já aberta (boot): começa a contar */
    st->tries = 0;
    return (echofi_decision_t){ECHOFI_ACT_SLEEP_TIMER, c->wait_s};
}

echofi_decision_t echofi_after_air(const echofi_cfg_t *c, echofi_state_t *st,
                                   int air_result, int door_open)
{
    if (air_result || !door_open) {
        st->tries = 0;
        return sleep_magnet();
    }
    if (++st->tries >= c->max_tries) { /* desiste até a porta fechar e abrir de novo */
        st->tries = 0;
        return sleep_magnet();
    }
    return (echofi_decision_t){ECHOFI_ACT_SLEEP_TIMER, c->retry_s};
}
