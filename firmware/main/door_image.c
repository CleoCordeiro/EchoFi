#include "door_image.h"

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

int door_preprocess(const uint8_t *gray, int width, int height,
                    const door_roi_t *roi, uint8_t out[DOOR_NN_LEN])
{
    if (!gray || !roi || !out || width <= 0 || height <= 0) {
        return -1;
    }
    int rx = clampi(roi->x, 0, 99) * width / 100;
    int ry = clampi(roi->y, 0, 99) * height / 100;
    int rw = clampi(roi->w, 1, 100) * width / 100;
    int rh = clampi(roi->h, 1, 100) * height / 100;
    if (rx + rw > width) rw = width - rx;
    if (ry + rh > height) rh = height - ry;
    if (rw < DOOR_NN_W / 2 || rh < DOOR_NN_H / 2) {
        return -1;
    }

    for (int oy = 0; oy < DOOR_NN_H; oy++) {
        int y0 = ry + oy * rh / DOOR_NN_H;
        int y1 = ry + (oy + 1) * rh / DOOR_NN_H;
        if (y1 <= y0) y1 = y0 + 1;
        for (int ox = 0; ox < DOOR_NN_W; ox++) {
            int x0 = rx + ox * rw / DOOR_NN_W;
            int x1 = rx + (ox + 1) * rw / DOOR_NN_W;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t sum = 0;
            for (int y = y0; y < y1; y++) {
                const uint8_t *row = gray + (size_t) y * width;
                for (int x = x0; x < x1; x++) {
                    sum += row[x];
                }
            }
            uint32_t n = (uint32_t) ((x1 - x0) * (y1 - y0));
            out[oy * DOOR_NN_W + ox] = (uint8_t) ((sum + n / 2) / n);
        }
    }
    return 0;
}

int door_mean_brightness(const uint8_t *gray, int width, int height)
{
    if (!gray || width <= 0 || height <= 0) return 0;
    uint64_t sum = 0;
    size_t n = (size_t) width * height;
    for (size_t i = 0; i < n; i++) sum += gray[i];
    return (int) (sum / n);
}

door_state_t door_decide(float p_open, int open_threshold_pct)
{
    float pct = p_open * 100.0f;
    if (pct >= (float) open_threshold_pct) return DOOR_OPEN;
    if (pct <= (float) (100 - open_threshold_pct)) return DOOR_CLOSED;
    return DOOR_UNKNOWN;
}

const char *door_state_name(door_state_t s)
{
    switch (s) {
    case DOOR_OPEN: return "aberta";
    case DOOR_CLOSED: return "fechada";
    default: return "desconhecida";
    }
}
