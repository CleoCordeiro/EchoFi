/* Controle LOCAL do ar-condicionado Samsung WindFree (CoAP sobre DTLS,
 * porta 49154), sem nuvem e sem token. */
#pragma once

#include <stdbool.h>

typedef enum {
    AIR_ERROR = -1, /* não deu para falar com o ar */
    AIR_OFF = 0,
    AIR_ON = 1,
} air_power_t;

air_power_t air_get_power(void);

/* true se o ar confirmou o desligamento. */
bool air_turn_off(void);
