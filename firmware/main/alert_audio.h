/* Aviso sonoro no alto-falante da própria placa (amp I2S MAX98357A). */
#pragma once

#include "esp_err.h"

/* Toca o aviso (bipes da config, volume da página de ajustes) e retorna. Sem efeito se
 * o alto-falante estiver desligado no menuconfig. */
esp_err_t alert_audio_play(void);

/* Toca `beeps` bipes no volume dado (1..100). */
esp_err_t alert_audio_beeps(int beeps, int volume_pct);
