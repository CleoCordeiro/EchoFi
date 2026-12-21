#include "air_control.h"

#include "esp_log.h"

static const char *TAG = "air";

/* PENDENTE: porta do cliente CoAP/DTLS que já foi validado no PC do Cléo
 * (C:\Users\sayde\projects\echofi-teste-local): leitura em
 * /hass/state/vs/0 e comando em /hass/command/vs/0. Enquanto isso não
 * entra, o ar é tratado como inalcançável (AIR_ERROR) e o ciclo nunca
 * tenta desligar nada. */
air_power_t air_get_power(void)
{
    ESP_LOGW(TAG, "controle local do ar ainda não implementado");
    return AIR_ERROR;
}

bool air_turn_off(void)
{
    ESP_LOGW(TAG, "controle local do ar ainda não implementado");
    return false;
}
