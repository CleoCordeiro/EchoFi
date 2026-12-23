/* Testa echofi_ble_proto.c: quadros em pedaços, arquivo com CRC, erros e pedaços fora de ordem.
 * Compila e roda sem BLE nem aparelho: make check */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "echofi_ble_proto.h"

static uint8_t g_out[4096];
static size_t g_out_n;
static int g_chunks_ok = 1, g_saved, g_exited, g_wifi_set;
static char g_cfg[260], g_ssid[40], g_pass[70];
static uint8_t g_file[EFB_FILE_MAX];
static size_t g_file_n;
static int g_file_slot;

static const char *h_id(void *c) { (void) c; return "T\"1"; }
static unsigned h_left(void *c) { (void) c; return 42; }
static int h_get(void *c, char *o, size_t m) { (void) c; return snprintf(o, m, "{\"ok\":true,\"x\":1}"); }
static int h_wifi(void *c, const char *s, const char *p) { (void) c; g_wifi_set++; strcpy(g_ssid, s); strcpy(g_pass, p); return 0; }
static int h_cfg(void *c, const char *j) { (void) c; if (strstr(j, "bad")) return -1; strcpy(g_cfg, j); return 0; }
static int h_file(void *c, int s, const uint8_t *d, size_t n) { (void) c; g_file_slot = s; memcpy(g_file, d, n); g_file_n = n; return 0; }
static int h_scan(void *c, char *o, size_t m) { (void) c; return snprintf(o, m, "{\"ok\":true,\"found\":[]}"); }
static int h_test(void *c) { (void) c; return 0; }
static int h_save(void *c) { (void) c; g_saved = 1; return 0; }
static void h_exit(void *c) { (void) c; g_exited = 1; }
static int h_send(void *c, const uint8_t *d, size_t n)
{
    (void) c;
    if (n < 1 || n > EFB_CHUNK) g_chunks_ok = 0;
    memcpy(g_out + g_out_n, d, n);
    g_out_n += n;
    return 0;
}
static const efb_host_t H = {NULL, h_id, h_left, h_get, h_wifi, h_cfg, h_file, h_scan, h_test, h_save, h_exit, h_send};

/* manda um quadro [op][carga] em pedaços de 19 bytes de dados */
static void send_frame(efb_t *p, uint8_t op, const void *pl, size_t n)
{
    uint8_t f[EFB_FRAME_MAX + 1];
    f[0] = op;
    if (n) memcpy(f + 1, pl, n);
    size_t total = n + 1, off = 0;
    uint8_t seq = 0;
    int first = 1;
    while (off < total) {
        size_t take = total - off < 19 ? total - off : 19;
        uint8_t ch[EFB_CHUNK];
        ch[0] = (uint8_t) ((first ? 0x80 : 0) | (off + take >= total ? 0x40 : 0) | (seq & 0x3F));
        memcpy(ch + 1, f + off, take);
        efb_rx(p, ch, take + 1);
        off += take;
        seq++;
        first = 0;
    }
}

/* junta os pedaços da resposta; devolve op e carga (em texto) */
static int read_reply(char *json, size_t max)
{
    size_t off = 0, n = 0;
    int op = -1;
    int first = 1;
    while (off < g_out_n) {
        uint8_t flags = g_out[off];
        size_t len = EFB_CHUNK; /* pedaços cheios; o último pode ser menor: vê onde acaba pelo flag */
        (void) len;
        assert(((flags & 0x80) != 0) == first);
        /* acha o fim do pedaço: o próximo "primeiro" ou o fim do buffer; como o último pedaço tem o bit 6,
           e os cheios têm 20 bytes, o tamanho é 20 até o último */
        size_t take = (flags & 0x40) ? g_out_n - off : EFB_CHUNK;
        assert(off + take <= g_out_n);
        for (size_t i = 1; i < take; i++) {
            if (first && i == 1) op = g_out[off + i];
            else if (n + 1 < max) json[n++] = (char) g_out[off + i];
        }
        first = 0;
        off += take;
        if (flags & 0x40) break;
    }
    json[n] = 0;
    g_out_n = 0;
    return op;
}

static int call(efb_t *p, uint8_t op, const void *pl, size_t n, char *json, size_t max)
{
    g_out_n = 0;
    send_frame(p, op, pl, n);
    assert(efb_poll(p) == 1);
    return read_reply(json, max);
}

int main(void)
{
    static efb_t p;
    char j[600];
    efb_init(&p, &H);

    assert(call(&p, EFB_OP_HELLO, "\x01", 1, j, sizeof j) == (EFB_OP_HELLO | 0x80));
    assert(strstr(j, "\"proto\":1") && strstr(j, "\"id\":\"T\\\"1\"") && strstr(j, "\"left\":42"));

    assert(call(&p, EFB_OP_GET, NULL, 0, j, sizeof j) == (EFB_OP_GET | 0x80) && !strcmp(j, "{\"ok\":true,\"x\":1}"));

    /* Wi-Fi: ssid\0senha */
    assert(call(&p, EFB_OP_WIFI, "Casa\0senha1234", 14, j, sizeof j) == (EFB_OP_WIFI | 0x80) && !strcmp(j, "{\"ok\":true}"));
    assert(!strcmp(g_ssid, "Casa") && !strcmp(g_pass, "senha1234"));
    call(&p, EFB_OP_WIFI, "Aberta\0", 7, j, sizeof j); /* rede aberta */
    assert(!strcmp(j, "{\"ok\":true}") && g_pass[0] == 0);
    call(&p, EFB_OP_WIFI, "Casa\0curta", 10, j, sizeof j); /* senha < 8 */
    assert(strstr(j, "bad_arg"));
    call(&p, EFB_OP_WIFI, "SemSeparador", 12, j, sizeof j);
    assert(strstr(j, "bad_arg"));
    int w = g_wifi_set;
    call(&p, EFB_OP_WIFI, "", 0, j, sizeof j);
    assert(strstr(j, "bad_arg") && g_wifi_set == w);

    /* configuração */
    const char *cfg = "{\"di\":\"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22\",\"wait_s\":180}";
    call(&p, EFB_OP_CFG, cfg, strlen(cfg), j, sizeof j);
    assert(!strcmp(j, "{\"ok\":true}") && strstr(g_cfg, "wait_s"));
    call(&p, EFB_OP_CFG, "{\"bad\":1}", 9, j, sizeof j);
    assert(strstr(j, "bad_arg"));

    /* arquivo de 1500 bytes em fatias de 400 */
    static uint8_t data[1500];
    for (size_t i = 0; i < sizeof data; i++) data[i] = (uint8_t) (i * 7 + 3);
    uint32_t crc = efb_crc32(data, sizeof data);
    uint8_t beg[7] = {EFB_SLOT_KEY, sizeof data & 255, sizeof data >> 8, (uint8_t) crc, (uint8_t) (crc >> 8), (uint8_t) (crc >> 16), (uint8_t) (crc >> 24)};
    call(&p, EFB_OP_FILE_BEGIN, beg, 7, j, sizeof j);
    assert(!strcmp(j, "{\"ok\":true}"));
    for (size_t off = 0; off < sizeof data; off += 400) {
        uint8_t fr[2 + 400];
        size_t n = sizeof data - off < 400 ? sizeof data - off : 400;
        fr[0] = (uint8_t) off;
        fr[1] = (uint8_t) (off >> 8);
        memcpy(fr + 2, data + off, n);
        call(&p, EFB_OP_FILE_DATA, fr, n + 2, j, sizeof j);
        assert(!strcmp(j, "{\"ok\":true}"));
    }
    call(&p, EFB_OP_FILE_END, NULL, 0, j, sizeof j);
    assert(!strcmp(j, "{\"ok\":true}") && g_file_n == sizeof data && g_file_slot == EFB_SLOT_KEY && !memcmp(g_file, data, sizeof data));

    /* CRC errado não grava */
    g_file_n = 0;
    beg[3] ^= 1;
    call(&p, EFB_OP_FILE_BEGIN, beg, 7, j, sizeof j);
    for (size_t off = 0; off < sizeof data; off += 400) {
        uint8_t fr[2 + 400];
        size_t n = sizeof data - off < 400 ? sizeof data - off : 400;
        fr[0] = (uint8_t) off; fr[1] = (uint8_t) (off >> 8);
        memcpy(fr + 2, data + off, n);
        call(&p, EFB_OP_FILE_DATA, fr, n + 2, j, sizeof j);
    }
    call(&p, EFB_OP_FILE_END, NULL, 0, j, sizeof j);
    assert(strstr(j, "crc") && g_file_n == 0);
    /* depois do erro não há arquivo aberto */
    call(&p, EFB_OP_FILE_END, NULL, 0, j, sizeof j);
    assert(strstr(j, "state"));
    /* fatia fora de ordem e arquivo grande demais */
    call(&p, EFB_OP_FILE_BEGIN, beg, 7, j, sizeof j);
    uint8_t fr[2 + 10] = {100, 0};
    call(&p, EFB_OP_FILE_DATA, fr, 12, j, sizeof j);
    assert(strstr(j, "offset"));
    uint8_t big[7] = {1, 0xFF, 0x0F, 0, 0, 0, 0};
    call(&p, EFB_OP_FILE_BEGIN, big, 7, j, sizeof j);
    assert(strstr(j, "too_big"));

    /* varredura e teste */
    assert(call(&p, EFB_OP_SCAN, NULL, 0, j, sizeof j) == (EFB_OP_SCAN | 0x80) && strstr(j, "found"));
    assert(call(&p, EFB_OP_TEST, NULL, 0, j, sizeof j) == (EFB_OP_TEST | 0x80) && !strcmp(j, "{\"ok\":true}"));

    /* op desconhecido */
    assert(call(&p, 0x55, NULL, 0, j, sizeof j) == 0xFF && strstr(j, "\"op\""));

    /* pedaço perdido: seq pula, o quadro vira erro "frame" */
    g_out_n = 0;
    {
        uint8_t a[20] = {0x80 | 0, EFB_OP_CFG}, b[20] = {0x40 | 2, 'x'}; /* falta o pedaço 1 */
        memset(a + 2, 'y', 18);
        efb_rx(&p, a, 20);
        efb_rx(&p, b, 2);
        assert(efb_poll(&p) == 1);
        assert(read_reply(j, sizeof j) == (EFB_OP_CFG | 0x80) && strstr(j, "frame"));
    }
    /* quadro grande demais */
    g_out_n = 0;
    {
        uint8_t ch[20];
        for (int i = 0; i < 40; i++) {
            ch[0] = (uint8_t) ((i == 0 ? 0x80 : 0) | (i == 39 ? 0x40 : 0) | (i & 0x3F));
            memset(ch + 1, 'z', 19);
            ch[1] = i == 0 ? EFB_OP_CFG : 'z';
            efb_rx(&p, ch, 20);
        }
        assert(efb_poll(&p) == 1);
        assert(strstr((read_reply(j, sizeof j), j), "frame"));
    }
    /* novo "primeiro" no meio de um quadro recomeça limpo */
    {
        uint8_t a[20] = {0x80, EFB_OP_CFG, 'q', 'q'};
        efb_rx(&p, a, 4);
        g_out_n = 0;
        send_frame(&p, EFB_OP_GET, NULL, 0);
        assert(efb_poll(&p) == 1);
        assert(read_reply(j, sizeof j) == (EFB_OP_GET | 0x80));
    }
    /* um quadro novo enquanto outro espera: ocupado */
    g_out_n = 0;
    send_frame(&p, EFB_OP_GET, NULL, 0);
    send_frame(&p, EFB_OP_GET, NULL, 0);
    assert(efb_poll(&p) == 1);
    read_reply(j, sizeof j);
    assert(efb_poll(&p) == 1);
    assert(read_reply(j, sizeof j) == 0xFF && strstr(j, "busy"));

    /* salvar e sair */
    call(&p, EFB_OP_SAVE, NULL, 0, j, sizeof j);
    assert(g_saved && !strcmp(j, "{\"ok\":true}"));
    call(&p, EFB_OP_EXIT, NULL, 0, j, sizeof j);
    assert(g_exited);

    assert(g_chunks_ok);
    efb_free(&p);
    printf("test_ble_proto: ok\n");
    return 0;
}
