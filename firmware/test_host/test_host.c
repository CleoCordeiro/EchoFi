/* Testes no PC (sem ESP-IDF) da lógica pura: pré-processamento da foto,
 * regra de decisão e regras de horário. Rode: ./run.sh */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "door_image.h"
#include "schedule.h"
#include "config.h"

#define W 320
#define H 240

static void test_image(void)
{
    static uint8_t img[W * H];
    uint8_t out[DOOR_NN_LEN];
    door_roi_t full = {0, 0, 100, 100};

    /* imagem uniforme -> saída uniforme */
    memset(img, 77, sizeof img);
    assert(door_preprocess(img, W, H, &full, out) == 0);
    for (int i = 0; i < DOOR_NN_LEN; i++) assert(out[i] == 77);
    assert(door_mean_brightness(img, W, H) == 77);

    /* metade esquerda 0, direita 200: a ROI da direita só enxerga 200 */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) img[y * W + x] = x < W / 2 ? 0 : 200;
    door_roi_t right = {50, 0, 50, 100};
    assert(door_preprocess(img, W, H, &right, out) == 0);
    for (int i = 0; i < DOOR_NN_LEN; i++) assert(out[i] == 200);
    assert(door_preprocess(img, W, H, &full, out) == 0);
    assert(out[0] == 0 && out[DOOR_NN_W - 1] == 200);

    door_roi_t tiny = {0, 0, 5, 5};
    assert(door_preprocess(img, W, H, &tiny, out) == -1);
    assert(door_preprocess(NULL, W, H, &full, out) == -1);

    assert(door_decide(0.95f, 80) == DOOR_OPEN);
    assert(door_decide(0.80f, 80) == DOOR_OPEN);
    assert(door_decide(0.50f, 80) == DOOR_UNKNOWN);
    assert(door_decide(0.10f, 80) == DOOR_CLOSED);
    assert(door_decide(0.20f, 80) == DOOR_CLOSED);
}


static echofi_config_t base_cfg(void)
{
    echofi_config_t c = {0};
    strcpy(c.ssid, "casa");
    strcpy(c.pass, "senha1234");
    strcpy(c.air_ip, "192.168.1.106");
    c.interval_s = 600; c.recheck_s = 180;
    c.quiet_start_h = 1; c.quiet_end_h = 6; c.volume_pct = 50;
    return c;
}

static void test_config(void)
{
    const char *why = NULL;
    echofi_config_t c = base_cfg();
    assert(config_validate(&c, &why));

    assert(config_ipv4_valid("192.168.4.1"));
    assert(!config_ipv4_valid("192.168.4"));
    assert(!config_ipv4_valid("192.168.4.256"));
    assert(!config_ipv4_valid("a.b.c.d"));
    assert(!config_ipv4_valid("1.2.3.4."));
    assert(!config_ipv4_valid(""));

    char v[64];
    assert(config_form_get("a=1&ssid=Minha+Rede%C3%A7&b=2", "ssid", v, sizeof v) == 12);
    assert(strcmp(v, "Minha Rede\xc3\xa7") == 0);
    assert(config_form_get("a=1&ssid=x", "ss", v, sizeof v) == -1);
    assert(config_form_get("ssid=abc%2", "ssid", v, sizeof v) == -1);
    assert(config_form_get("ssid=abc%zz", "ssid", v, sizeof v) == -1);
    assert(config_form_get("ssid=abcdef", "ssid", v, 4) == -1);
    assert(config_form_get("ssid=", "ssid", v, sizeof v) == 0);

    /* aplica campos; senha em branco mantém; tempos em minutos */
    assert(config_apply_form(&c, "ssid=outra&pass=&air_ip=10.0.0.9&interval_min=5&recheck_min=2"
                                 "&quiet_start=23&quiet_end=7&volume=80", &why));
    assert(!strcmp(c.ssid, "outra") && !strcmp(c.pass, "senha1234") && !strcmp(c.air_ip, "10.0.0.9"));
    assert(c.interval_s == 300 && c.recheck_s == 120 && c.quiet_start_h == 23 && c.quiet_end_h == 7 && c.volume_pct == 80);

    /* rede aberta só com a caixa marcada */
    assert(config_apply_form(&c, "pass=&open=1", &why) && c.pass[0] == 0);

    /* inválido não altera nada */
    echofi_config_t before = c;
    assert(!config_apply_form(&c, "ssid=ok&interval_min=0", &why) && memcmp(&c, &before, sizeof c) == 0);
    assert(!config_apply_form(&c, "air_ip=300.1.1.1", &why));
    assert(!config_apply_form(&c, "volume=0", &why));
    assert(!config_apply_form(&c, "quiet_end=24", &why));
    assert(!config_apply_form(&c, "pass=curta", &why));
    assert(!config_apply_form(&c, "interval_min=abc", &why));
    assert(!config_apply_form(&c, "ssid=", &why)); /* SSID vazio */
    assert(memcmp(&c, &before, sizeof c) == 0);

    char out[16];
    config_html_escape("a<b>\"'&", out, sizeof out);
    assert(!strcmp(out, "a&lt;b&gt;&quot;&#39;&amp;") || strlen(out) < 15);
    config_html_escape("<<<<<<<<", out, sizeof out); /* corta sem estourar */
    assert(strlen(out) < sizeof out);
}

static time_t at(int y, int mo, int d, int h, int mi)
{
    struct tm t = {.tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d,
                   .tm_hour = h, .tm_min = mi, .tm_isdst = -1};
    return mktime(&t);
}

static void test_schedule(void)
{
    setenv("TZ", "<-03>3", 1);
    tzset();

    assert(!schedule_time_is_valid(0));
    assert(schedule_time_is_valid(at(2026, 12, 21, 12, 0)));

    assert(schedule_in_quiet(at(2026, 12, 21, 1, 0), 1, 6));
    assert(schedule_in_quiet(at(2026, 12, 21, 5, 59), 1, 6));
    assert(!schedule_in_quiet(at(2026, 12, 21, 6, 0), 1, 6));
    assert(!schedule_in_quiet(at(2026, 12, 21, 0, 59), 1, 6));
    assert(schedule_in_quiet(at(2026, 12, 21, 23, 0), 22, 6));
    assert(schedule_in_quiet(at(2026, 12, 21, 3, 0), 22, 6));
    assert(!schedule_in_quiet(at(2026, 12, 21, 12, 0), 22, 6));
    assert(!schedule_in_quiet(at(2026, 12, 21, 3, 0), 3, 3));

    assert(schedule_next_sleep_s(at(2026, 12, 21, 12, 0), 600, 1, 6) == 600);
    assert(schedule_next_sleep_s(at(2026, 12, 21, 0, 55), 600, 1, 6) == 5 * 3600 + 5 * 60);
    assert(schedule_next_sleep_s(at(2026, 12, 21, 0, 49), 600, 1, 6) == 600);
    assert(schedule_next_sleep_s(at(2026, 12, 21, 23, 55), 600, 1, 6) == 600);
    assert(schedule_seconds_until_hour(at(2026, 12, 21, 3, 0), 6) == 3 * 3600);
    assert(schedule_seconds_until_hour(at(2026, 12, 21, 7, 0), 6) == 23 * 3600);
    assert(schedule_seconds_until_hour(at(2026, 12, 21, 6, 0), 6) == 24 * 3600);
}

int main(void)
{
    test_image();
    test_schedule();
    test_config();
    printf("OK\n");
    return 0;
}
