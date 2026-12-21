/* Câmera da Freenove ESP32-WROVER CAM (OV3660), sempre em tons de cinza
 * QVGA, quadro na PSRAM. Sem cartão SD: o leitor nunca é inicializado. */
#pragma once

#include "esp_err.h"
#include "esp_camera.h"

esp_err_t door_camera_init(void);

/* Descarta alguns quadros (exposição automática se acertar) e devolve o
 * seguinte. Devolva com esp_camera_fb_return(). NULL se falhar. */
camera_fb_t *door_camera_grab(int warmup_frames);

/* Coloca o sensor em standby (a Freenove não liga o pino PWDN, então é por
 * registrador), para o clock e libera a câmera. */
void door_camera_shutdown(void);
