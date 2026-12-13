#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Liga a captura de CSI (Channel State Information) e começa a
 *        imprimir uma linha por pacote recebido na console serial.
 *
 * Formato de cada linha (CSV, uma amostra por linha):
 *   CSI,<timestamp_us>,<rssi>,<canal>,<sig_mode>,<mac_origem>,<n_valores>,<v0>,<v1>,...
 *
 * Os valores v0..vN são os bytes crus do buffer de CSI (pares
 * imaginário,real por subportadora, int8). Quem grava do lado do PC
 * (tools/collect.py) converte isso em amplitude por subportadora.
 *
 * Só deve ser chamada depois que a interface Wi-Fi estiver inicializada
 * (esp_wifi_init), mas pode ser antes ou depois da conexão ao AP.
 */
esp_err_t csi_capture_start(void);

/** @brief Desliga a captura de CSI. */
esp_err_t csi_capture_stop(void);

#ifdef __cplusplus
}
#endif
