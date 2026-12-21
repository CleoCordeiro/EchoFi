#include "alert_audio.h"

#include <math.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_ECHOFI_SPEAKER_ENABLE
#include "driver/i2s_std.h"

static const char *TAG = "audio";

#define SAMPLE_RATE 16000
#define TONE_HZ     1000
#define BEEP_MS     250
#define GAP_MS      200
#define CHUNK       256

static void write_tone(i2s_chan_handle_t tx, int ms, bool tone)
{
    static int16_t buf[CHUNK];
    const float amp = 32767.0f * (CONFIG_ECHOFI_SPEAKER_VOLUME_PCT / 100.0f) * 0.6f;
    int total = SAMPLE_RATE * ms / 1000;
    static float phase;
    for (int done = 0; done < total; done += CHUNK) {
        int n = total - done < CHUNK ? total - done : CHUNK;
        for (int i = 0; i < n; i++) {
            buf[i] = tone ? (int16_t) (amp * sinf(phase)) : 0;
            phase += 2.0f * (float) M_PI * TONE_HZ / SAMPLE_RATE;
            if (phase > 2.0f * (float) M_PI) phase -= 2.0f * (float) M_PI;
        }
        size_t written;
        i2s_channel_write(tx, buf, n * sizeof(int16_t), &written, 1000);
    }
}

esp_err_t alert_audio_play(void)
{
    /* I2S0 fica com a câmera no ESP32; o áudio usa I2S1. */
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    cc.auto_clear = true;
    i2s_chan_handle_t tx;
    esp_err_t err = i2s_new_channel(&cc, &tx, NULL);
    if (err != ESP_OK) return err;

    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = CONFIG_ECHOFI_SPEAKER_BCLK_GPIO,
            .ws = CONFIG_ECHOFI_SPEAKER_LRC_GPIO,
            .dout = CONFIG_ECHOFI_SPEAKER_DIN_GPIO,
            .din = I2S_GPIO_UNUSED,
        },
    };
    err = i2s_channel_init_std_mode(tx, &sc);
    if (err == ESP_OK) err = i2s_channel_enable(tx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S falhou: 0x%x", err);
        i2s_del_channel(tx);
        return err;
    }

    for (int i = 0; i < CONFIG_ECHOFI_SPEAKER_BEEPS; i++) {
        write_tone(tx, BEEP_MS, true);
        write_tone(tx, GAP_MS, false);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
    i2s_channel_disable(tx);
    i2s_del_channel(tx);
    return ESP_OK;
}
#else
esp_err_t alert_audio_play(void) { return ESP_OK; }
#endif
