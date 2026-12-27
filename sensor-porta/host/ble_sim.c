/* Simulador do lado do sensor para o protocolo BLE (docs/ble-gatt.md).
 * Usa o MESMO código do firmware (echofi_ble_proto.c e echofi_settings.c); só o
 * "rádio" é trocado por stdin/stdout: uma linha de texto por pedaço, em hexadecimal.
 *   ./ble_sim <pasta-dos-arquivos> [senha-inicial] [pino-do-ímã]   (sem senha, ou "", vale a de fábrica)
 * entrada: pedaços que o celular escreveria (RX); saída: pedaços que o sensor notificaria (TX).
 * Serve para testar tools/echofi_ble.py sem aparelho e sem Bluetooth no PC. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "echofi_ble_proto.h"
#include "echofi_settings.h"

#define PIN_MASK 0x15F3C3C3u
static echofi_settings_t g_set;
static echofi_pins_t g_pins = {-1, -1, 1};
static char g_ssid[33], g_pass[64];
static int g_pem, g_key, g_test_done, g_quit;
static const char *g_dir = ".";
static char g_pw[40]; /* senha guardada ("" = de fábrica) */

static const char *h_id(void *c)
{
    (void) c;
    return "SIM1";
}
static unsigned h_left(void *c)
{
    (void) c;
    return 300;
}

static int h_get(void *c, char *out, size_t max)
{
    (void) c;
    char cfg[200];
    echofi_settings_to_json(&g_set, cfg, sizeof cfg);
    int n =
        snprintf(out, max,
                 "{\"ok\":true,\"wifi\":{\"staged\":%s,\"ip\":\"\",\"ok\":false},\"cfg\":%s,"
                 "\"pins\":{\"door\":%d,\"btn\":%d,\"pull\":%d,\"level\":-1},"
                 "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},\"left\":300}",
                 g_ssid[0] ? "true" : "false", cfg, g_pins.door, g_pins.btn, g_pins.pull, g_pem ? "true" : "false",
                 g_key ? "true" : "false", g_test_done ? "done" : "idle", g_test_done ? "simulado: ar desligado" : "");
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int h_wifi(void *c, const char *s, const char *p)
{
    (void) c;
    snprintf(g_ssid, sizeof g_ssid, "%s", s);
    snprintf(g_pass, sizeof g_pass, "%s", p);
    return 0;
}

static int h_cfg(void *c, const char *j)
{
    (void) c;
    if (echofi_pins_from_json(&g_pins, j, PIN_MASK) != 0) return -1;
    return echofi_settings_from_json(&g_set, j);
}

static int h_file(void *c, int slot, const uint8_t *d, size_t n)
{
    (void) c;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_dir, slot == EFB_SLOT_PEM ? "client.pem" : "client.key");
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fwrite(d, 1, n, f);
    fclose(f);
    if (slot == EFB_SLOT_PEM) g_pem = 1;
    else g_key = 1;
    return 0;
}

static int h_scan(void *c, char *out, size_t max)
{
    (void) c;
    snprintf(out, max,
             "{\"ok\":true,\"found\":[{\"di\":\"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22\",\"ip\":\"192.168.1.106\","
             "\"port\":49154,\"name\":\"Ar-condicionado\"}]}");
    return 0;
}

static int h_test(void *c)
{
    (void) c;
    g_test_done = 1;
    return 0;
}
static int h_save(void *c)
{
    (void) c;
    fprintf(stderr, "SAVE ssid=%s\n", g_ssid);
    g_quit = 1;
    return 0;
}
static void h_exit(void *c)
{
    (void) c;
    fprintf(stderr, "EXIT\n");
    g_quit = 1;
}

static int h_getpass(void *c, char *o, size_t m)
{
    (void) c;
    (void) m;
    strcpy(o, g_pw);
    return (int) strlen(g_pw);
}
static int h_setpass(void *c, const char *pw)
{
    (void) c;
    snprintf(g_pw, sizeof g_pw, "%s", pw);
    fprintf(stderr, "SENHA trocada\n");
    return 0;
}
static void h_rand(void *c, uint8_t *o, size_t n)
{
    (void) c;
    for (size_t i = 0; i < n; i++) o[i] = (uint8_t) rand();
}

/* a cada leitura o "ímã" (P8) muda de nível, para exercitar a descoberta do pino */
static int h_pins(void *c, int pull, char *o, size_t m)
{
    (void) c;
    static int k;
    unsigned mask = PIN_MASK, lv = pull == 2 ? 0 : mask;
    if (k++ & 1) lv ^= 1u << 8;
    return snprintf(o, m, "{\"ok\":true,\"mask\":%u,\"level\":%u,\"pull\":%d}", mask, lv, pull);
}

static int h_send(void *c, const uint8_t *d, size_t n)
{
    (void) c;
    for (size_t i = 0; i < n; i++) printf("%02x", d[i]);
    printf("\n");
    fflush(stdout);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) g_dir = argv[1];
    if (argc > 2) snprintf(g_pw, sizeof g_pw, "%s", argv[2]);
    if (argc > 3) g_pins.door = atoi(argv[3]); /* firmware que já sai com o pino definido */
    echofi_settings_defaults(&g_set);
    srand((unsigned) time(NULL) ^ (unsigned) getpid());
    static const efb_host_t h = {NULL,   h_id,   h_left, h_get,  h_wifi,    h_cfg,     h_file, h_scan,
                                 h_test, h_save, h_exit, h_send, h_getpass, h_setpass, h_rand, h_pins};
    efb_t *p = malloc(sizeof *p);
    efb_init(p, &h);
    char line[128];
    while (!g_quit && fgets(line, sizeof line, stdin)) {
        uint8_t buf[EFB_CHUNK + 4];
        size_t n = 0;
        for (char *s = line; s[0] && s[1] && s[0] != '\n' && n < sizeof buf; s += 2) {
            unsigned v;
            if (sscanf(s, "%2x", &v) != 1) break;
            buf[n++] = (uint8_t) v;
        }
        if (n > EFB_CHUNK) continue; /* o BLE real nunca entrega mais que isso */
        efb_rx(p, buf, n);
        efb_poll(p);
    }
    efb_free(p);
    free(p);
    return 0;
}
