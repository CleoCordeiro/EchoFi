/* Junta câmera + pré-processamento + rede e devolve o estado da porta. */
#pragma once

#include "esp_err.h"
#include "door_image.h"
#include "esp_camera.h"

typedef struct {
    door_state_t state;
    int brightness;   /* 0..255, foto inteira */
    float p_open;     /* -1 se a rede não rodou (escuro, sem modelo) */
    const char *why;  /* motivo quando desconhecida */
} door_result_t;

/* Lê a ROI salva na NVS e carrega o modelo (se existir). */
esp_err_t door_detector_init(void);

/* Liga a câmera, tira a foto, classifica e desliga a câmera. */
esp_err_t door_detector_observe_once(door_result_t *r);

/* Variante para quando a câmera já está ligada (modo de configuração). */
esp_err_t door_detector_observe(door_result_t *r);

door_roi_t door_detector_get_roi(void);
esp_err_t door_detector_set_roi(door_roi_t roi);
bool door_detector_has_model(void);
