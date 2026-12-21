#include "training_capture.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"

#include "door_camera.h"
#include "door_detector.h"
#include "schedule.h"

static const char *TAG = "train";
#define MOUNT "/sdcard"

static sdmmc_card_t *s_card;
static training_status_t s_st;

static esp_err_t mount_sd(void)
{
    if (s_card) return ESP_OK;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.flags = SDMMC_HOST_FLAG_1BIT;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount_config_t mc = {
        .format_if_mount_failed = false, /* nunca formata o cartão do Cléo */
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &mc, &s_card);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cartão SD não montou (0x%x): sem cartão, ou não é FAT32?", err);
        s_card = NULL;
        s_st.sd_ok = false;
        return err;
    }
    s_st.sd_ok = true;
    mkdir(MOUNT "/door", 0777);
    mkdir(MOUNT "/door/open", 0777);
    mkdir(MOUNT "/door/closed", 0777);
    ESP_LOGI(TAG, "cartão SD montado");
    return ESP_OK;
}

static void write_roi_json(void)
{
    door_roi_t r = door_detector_get_roi();
    FILE *f = fopen(MOUNT "/door/roi.json", "w");
    if (!f) return;
    fprintf(f, "{\"x\": %d, \"y\": %d, \"w\": %d, \"h\": %d}", r.x, r.y, r.w, r.h);
    fclose(f);
}

esp_err_t training_shot(const char *label)
{
    bool open = label && strcmp(label, "open") == 0;
    bool closed = label && strcmp(label, "closed") == 0;
    if (!open && !closed) return ESP_ERR_INVALID_ARG;

    esp_err_t err = mount_sd();
    if (err != ESP_OK) return err;

    camera_fb_t *fb = door_camera_grab(CONFIG_ECHOFI_CAM_WARMUP_FRAMES);
    if (!fb) return ESP_FAIL;

    char name[40];
    time_t now = time(NULL);
    if (schedule_time_is_valid(now)) {
        struct tm t;
        localtime_r(&now, &t);
        snprintf(name, sizeof name, "%04d%02d%02d-%02d_%02d%02d", t.tm_year + 1900, t.tm_mon + 1,
                 t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    } else { /* sem hora: nome por segundos desde o boot, como uma sessão só */
        snprintf(name, sizeof name, "boot-00_%04d", (int) (esp_log_timestamp() / 1000) % 10000);
    }
    snprintf(s_st.last, sizeof s_st.last, MOUNT "/door/%s/%s.pgm", label, name);

    FILE *f = fopen(s_st.last, "wb");
    if (!f) {
        esp_camera_fb_return(fb);
        ESP_LOGE(TAG, "não consegui criar %s", s_st.last);
        return ESP_FAIL;
    }
    fprintf(f, "P5\n%d %d\n255\n", (int) fb->width, (int) fb->height);
    size_t w = fwrite(fb->buf, 1, fb->len, f);
    fclose(f);
    esp_camera_fb_return(fb);
    if (w != fb->len) return ESP_FAIL;

    write_roi_json();
    if (open) s_st.n_open++; else s_st.n_closed++;
    ESP_LOGI(TAG, "foto %s salva (%s)", label, s_st.last);
    return ESP_OK;
}

void training_status(training_status_t *st)
{
    *st = s_st;
}

void training_close(void)
{
    if (!s_card) return;
    esp_vfs_fat_sdcard_unmount(MOUNT, s_card);
    s_card = NULL;
    ESP_LOGI(TAG, "cartão SD desmontado");
}
