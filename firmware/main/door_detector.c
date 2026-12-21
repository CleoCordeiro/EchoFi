#include "door_detector.h"

#include "esp_log.h"
#include "nvs.h"

#include "door_camera.h"
#include "door_nn.h"

static const char *TAG = "door";

static door_roi_t s_roi = {0, 0, 100, 100};
static bool s_has_model;
static uint8_t s_img[DOOR_NN_LEN];

esp_err_t door_detector_init(void)
{
    nvs_handle_t h;
    if (nvs_open("echofi", NVS_READONLY, &h) == ESP_OK) {
        uint8_t b[4];
        size_t len = sizeof b;
        if (nvs_get_blob(h, "roi", b, &len) == ESP_OK && len == 4) {
            s_roi = (door_roi_t){b[0], b[1], b[2], b[3]};
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "ROI x=%d y=%d w=%d h=%d", s_roi.x, s_roi.y, s_roi.w, s_roi.h);

    s_has_model = (door_nn_init() == ESP_OK);
    return ESP_OK;
}

door_roi_t door_detector_get_roi(void) { return s_roi; }

bool door_detector_has_model(void) { return s_has_model; }

esp_err_t door_detector_set_roi(door_roi_t roi)
{
    if (roi.w < 20 || roi.h < 20 || roi.x > 99 || roi.y > 99 ||
        roi.x + roi.w > 100 || roi.y + roi.h > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open("echofi", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    uint8_t b[4] = {roi.x, roi.y, roi.w, roi.h};
    err = nvs_set_blob(h, "roi", b, sizeof b);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) s_roi = roi;
    return err;
}

esp_err_t door_detector_observe(door_result_t *r)
{
    r->state = DOOR_UNKNOWN;
    r->p_open = -1.0f;
    r->why = "";

    camera_fb_t *fb = door_camera_grab(CONFIG_ECHOFI_CAM_WARMUP_FRAMES);
    if (!fb) {
        r->brightness = 0;
        r->why = "sem foto";
        return ESP_FAIL;
    }

    r->brightness = door_mean_brightness(fb->buf, fb->width, fb->height);
    int rc = door_preprocess(fb->buf, fb->width, fb->height, &s_roi, s_img);
    esp_camera_fb_return(fb);

    if (rc != 0) {
        r->why = "ROI inválida";
        return ESP_ERR_INVALID_ARG;
    }
    if (r->brightness < CONFIG_ECHOFI_MIN_BRIGHTNESS) {
        r->why = "escuro demais";
        return ESP_OK;
    }
    if (!s_has_model) {
        r->why = "sem modelo";
        return ESP_OK;
    }
    esp_err_t err = door_nn_infer(s_img, &r->p_open);
    if (err != ESP_OK) {
        r->why = "falha na rede";
        return err;
    }
    r->state = door_decide(r->p_open, CONFIG_ECHOFI_OPEN_THRESHOLD_PCT);
    if (r->state == DOOR_UNKNOWN) r->why = "rede em dúvida";
    return ESP_OK;
}

esp_err_t door_detector_observe_once(door_result_t *r)
{
    esp_err_t err = door_camera_init();
    if (err != ESP_OK) {
        r->state = DOOR_UNKNOWN;
        r->p_open = -1.0f;
        r->brightness = 0;
        r->why = "câmera não iniciou";
        return err;
    }
    err = door_detector_observe(r);
    door_camera_shutdown();
    return err;
}
