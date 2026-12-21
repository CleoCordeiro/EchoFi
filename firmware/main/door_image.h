/* Pré-processamento da foto e regra de decisão da porta. C puro (sem
 * ESP-IDF), testado no PC em firmware/test_host.
 *
 * A rede neural (door_nn.cc) recebe a região da porta reduzida para
 * 96x96 em tons de cinza. O treino (tools/door_model/) usa exatamente a
 * mesma conta, então mexer aqui exige retreinar o modelo.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>

#define DOOR_NN_W 96
#define DOOR_NN_H 96
#define DOOR_NN_LEN (DOOR_NN_W * DOOR_NN_H)

/* Região de interesse, em porcentagem da imagem (0..100). */
typedef struct {
    uint8_t x, y, w, h;
} door_roi_t;

typedef enum {
    DOOR_UNKNOWN = 0, /* escuro demais, sem modelo ou rede em dúvida: não age */
    DOOR_CLOSED,
    DOOR_OPEN,
} door_state_t;

/* Recorta a ROI e reduz para 96x96 por média de blocos. Retorna 0 se ok,
 * -1 se imagem/ROI inválidas. `gray` tem width*height bytes. */
int door_preprocess(const uint8_t *gray, int width, int height,
                    const door_roi_t *roi, uint8_t out[DOOR_NN_LEN]);

/* Brilho médio da imagem inteira (0..255), para detectar quarto escuro. */
int door_mean_brightness(const uint8_t *gray, int width, int height);

/* Decide a partir da probabilidade de "aberta" (0..1) dada pela rede.
 * ABERTA se p*100 >= open_threshold_pct; FECHADA se p*100 <= 100 -
 * open_threshold_pct; no meio fica DESCONHECIDA (o ciclo não faz nada).
 * Assim só desliga o ar quando a rede está bem segura. */
door_state_t door_decide(float p_open, int open_threshold_pct);

const char *door_state_name(door_state_t s);
