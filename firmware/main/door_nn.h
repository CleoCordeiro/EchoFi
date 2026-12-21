/* Rede neural da porta (TensorFlow Lite Micro, int8). */
#pragma once

#include "esp_err.h"
#include "door_image.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ESP_ERR_NOT_FOUND se o firmware foi buildado sem firmware/model/door.tflite. */
esp_err_t door_nn_init(void);

/* img: 96x96 tons de cinza (saída de door_preprocess). p_open: 0..1. */
esp_err_t door_nn_infer(const uint8_t img[DOOR_NN_LEN], float *p_open);

#ifdef __cplusplus
}
#endif
