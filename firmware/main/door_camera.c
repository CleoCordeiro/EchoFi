#include "door_camera.h"

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "cam";
static bool s_on;
static bool s_color;
static SemaphoreHandle_t s_lock;

/* Pinos da Freenove ESP32-WROVER CAM. PWDN e RESET não são ligados. */
static esp_err_t init_mode(bool color)
{

    camera_config_t cfg = {
        .pin_pwdn = -1,
        .pin_reset = -1,
        .pin_xclk = 21,
        .pin_sccb_sda = 26,
        .pin_sccb_scl = 27,
        .sccb_i2c_port = 0,
        .pin_d7 = 35,
        .pin_d6 = 34,
        .pin_d5 = 39,
        .pin_d4 = 36,
        .pin_d3 = 19,
        .pin_d2 = 18,
        .pin_d1 = 5,
        .pin_d0 = 4,
        .pin_vsync = 25,
        .pin_href = 23,
        .pin_pclk = 22,
        .xclk_freq_hz = 20000000,
        .ledc_timer = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = color ? PIXFORMAT_JPEG : PIXFORMAT_GRAYSCALE,
        .frame_size = FRAMESIZE_QVGA,
        .jpeg_quality = 12,
        .fb_count = color ? 2 : 1,
        .fb_location = CAMERA_FB_IN_PSRAM,
        .grab_mode = CAMERA_GRAB_LATEST,
    };

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_camera_init falhou: 0x%x", err);
        return err;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        /* Sem LED IR: deixa o sensor ganhar o máximo que der no escuro. */
        s->set_gain_ctrl(s, 1);
        s->set_exposure_ctrl(s, 1);
        s->set_aec2(s, 1);
        s->set_gainceiling(s, GAINCEILING_64X);
    }
    s_on = true;
    s_color = color;
    return ESP_OK;
}

esp_err_t door_camera_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (s_on) return ESP_OK;
    return init_mode(false);
}

void door_camera_lock(void) { if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY); }
void door_camera_unlock(void) { if (s_lock) xSemaphoreGive(s_lock); }
bool door_camera_is_color(void) { return s_on && s_color; }

/* Troca entre cinza (IA e fotos de treino) e JPEG colorido (prévia ao vivo).
 * O driver não troca o formato com a câmera rodando: reinicia (~0,5 s). */
esp_err_t door_camera_set_color(bool color)
{
    if (!s_on) return ESP_ERR_INVALID_STATE;
    if (s_color == color) return ESP_OK;
    esp_camera_deinit();
    s_on = false;
    return init_mode(color);
}

camera_fb_t *door_camera_grab(int warmup_frames)
{
    if (!s_on) return NULL;
    if (s_color && door_camera_set_color(false) != ESP_OK) return NULL; /* a IA lê cinza */
    vTaskDelay(pdMS_TO_TICKS(100));
    for (int i = 0; i < warmup_frames; i++) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
    }
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) ESP_LOGE(TAG, "sem quadro da câmera");
    return fb;
}

void door_camera_shutdown(void)
{
    if (!s_on) return;
    sensor_t *s = esp_camera_sensor_get();
    if (s && s->id.PID == OV3660_PID) {
        /* OV3660: registrador 0x3008, bit 6 = software power down. */
        s->set_reg(s, 0x3008, 0x40, 0x40);
    }
    esp_camera_deinit();
    s_on = false;
}
