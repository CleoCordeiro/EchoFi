/* Câmera da Freenove ESP32-WROVER CAM (OV3660), sempre em tons de cinza
 * QVGA, quadro na PSRAM. Sem cartão SD: o leitor nunca é inicializado. */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "esp_camera.h"

esp_err_t door_camera_init(void);

/* Trava para quem usa a câmera em mais de uma tarefa (modo de configuração). */
void door_camera_lock(void);
void door_camera_unlock(void);

/* true se a câmera está em JPEG colorido (prévia ao vivo). door_camera_grab()
 * sempre volta para cinza, que é o que a IA e as fotos de treino usam. */
bool door_camera_is_color(void);
esp_err_t door_camera_set_color(bool color);

/* Descarta alguns quadros (exposição automática se acertar) e devolve o
 * seguinte. Devolva com esp_camera_fb_return(). NULL se falhar. */
camera_fb_t *door_camera_grab(int warmup_frames);

/* Coloca o sensor em standby (a Freenove não liga o pino PWDN, então é por
 * registrador), para o clock e libera a câmera. */
void door_camera_shutdown(void);
