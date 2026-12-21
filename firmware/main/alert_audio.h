/* Aviso sonoro no alto-falante da própria placa (amp I2S MAX98357A). */
#pragma once

#include "esp_err.h"

/* Toca o aviso (série de bipes) e retorna quando terminar. Sem efeito se
 * o alto-falante estiver desligado no menuconfig. */
esp_err_t alert_audio_play(void);
