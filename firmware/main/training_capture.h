/* Fotos de treino no cartão SD (só no modo de configuração).
 *
 * O cartão só é montado aqui (1 bit: CLK=GPIO14, CMD=GPIO15, D0=GPIO2) e
 * desmontado ao fim da janela de configuração, então o resto do ciclo
 * continua sem usar o leitor. Atenção: GPIO14/15 são também os pinos do
 * alto-falante (BCLK/DIN); nunca estão em uso ao mesmo tempo.
 *
 * Estrutura gravada (a mesma que tools/door_model/train.py lê):
 *   /sdcard/door/open/<AAAAMMDD-HH>_<MMSS>.pgm
 *   /sdcard/door/closed/<AAAAMMDD-HH>_<MMSS>.pgm
 *   /sdcard/door/roi.json
 * Fotos da mesma hora ficam na mesma "sessão" na validação. Copie a pasta
 * door/ do cartão para data/door/ no PC e rode tools/door_model/train.py. */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    bool sd_ok;
    int n_open;    /* fotos tiradas desde o boot */
    int n_closed;
    char last[64]; /* caminho da última foto */
} training_status_t;

/* Tira uma foto (câmera já ligada) e grava rotulada ("open" ou "closed").
 * Monta o cartão na primeira vez. */
esp_err_t training_shot(const char *label);

void training_status(training_status_t *st);

/* Desmonta o cartão (chame ao fim do modo de configuração). */
void training_close(void);
