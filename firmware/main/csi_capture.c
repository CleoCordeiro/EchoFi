#include "csi_capture.h"

#include <stdio.h>
#include <inttypes.h>

#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "csi_capture";

/* Imprime uma amostra de CSI na console serial. Mantemos esta função curta
 * e sem alocação de memória: ela roda no contexto do driver Wi-Fi e precisa
 * devolver rápido para não atrasar o rádio. A conversão para amplitude por
 * subportadora, filtragem e qualquer lógica mais pesada ficam do lado do PC
 * (tools/collect.py) nesta fase; mais adiante isso entra no próprio ESP32. */
static void IRAM_ATTR csi_rx_cb(void *ctx, wifi_csi_info_t *info)
{
    (void)ctx;
    if (info == NULL || info->buf == NULL || info->len == 0) {
        return;
    }

    /* Cabeçalho da linha: tempo, RSSI, canal, modo do sinal e MAC de quem
     * enviou o pacote (normalmente o roteador, por causa do ping). */
    printf("CSI,%" PRId64 ",%d,%u,%u,%02x:%02x:%02x:%02x:%02x:%02x,%u",
           esp_timer_get_time(),
           info->rx_ctrl.rssi,
           info->rx_ctrl.channel,
           info->rx_ctrl.sig_mode,
           info->mac[0], info->mac[1], info->mac[2],
           info->mac[3], info->mac[4], info->mac[5],
           info->len);

    for (uint16_t i = 0; i < info->len; i++) {
        printf(",%d", info->buf[i]);
    }
    printf("\n");
}

esp_err_t csi_capture_start(void)
{
    wifi_csi_config_t config = {
        .lltf_en = true,
        .htltf_en = true,
        .stbc_htltf2_en = true,
        .ltf_merge_en = true,
        .channel_filter_en = true,
        .manu_scale = false,
        .shift = 0,
        .dump_ack_en = false,
    };

    esp_err_t err = esp_wifi_set_csi_config(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_csi_config falhou: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_wifi_set_csi_rx_cb(csi_rx_cb, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_csi_rx_cb falhou: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_wifi_set_csi(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_csi falhou: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Captura de CSI ligada");
    return ESP_OK;
}

esp_err_t csi_capture_stop(void)
{
    return esp_wifi_set_csi(false);
}
