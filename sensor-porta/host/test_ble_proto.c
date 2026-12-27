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

static const char *h_id(void *c)
{
    (void) c;
    return "T\"1";
}
static unsigned h_left(void *c)
{
    (void) c;
    return 42;
}
static int h_get(void *c, char *o, size_t m)
{
    (void) c;
    return snprintf(o, m, "{\"ok\":true,\"x\":1}");
}
static int h_wifi(void *c, const char *s, const char *p)
{
    (void) c;
    g_wifi_set++;
    strcpy(g_ssid, s);
    strcpy(g_pass, p);
    return 0;
}
static int h_cfg(void *c, const char *j)
{
    (void) c;
    if (strstr(j, "bad")) return -1;
    strcpy(g_cfg, j);
    return 0;
}
static int h_file(void *c, int s, const uint8_t *d, size_t n)
{
    (void) c;
    g_file_slot = s;
    memcpy(g_file, d, n);
    g_file_n = n;
    return 0;
}
static int h_scan(void *c, char *o, size_t m)
{
    (void) c;
    return snprintf(o, m, "{\"ok\":true,\"found\":[]}");
}
static int h_test(void *c)
{
    (void) c;
    return 0;
}
static int h_save(void *c)
{
    (void) c;
    g_saved = 1;
    return 0;
}
static void h_exit(void *c)
{
    (void) c;
    g_exited = 1;
}
static int h_send(void *c, const uint8_t *d, size_t n)
{
    (void) c;
    if (n < 1 || n > EFB_CHUNK) g_chunks_ok = 0;
    memcpy(g_out + g_out_n, d, n);
    g_out_n += n;
    return 0;
}
static char g_stored[40];
static int h_getpass(void *c, char *o, size_t m)
{
    (void) c;
    (void) m;
    strcpy(o, g_stored);
    return (int) strlen(g_stored);
}
static int h_setpass(void *c, const char *pw)
{
    (void) c;
    strcpy(g_stored, pw);
    return 0;
}
static void h_rand(void *c, uint8_t *o, size_t n)
{
    (void) c;
    static uint8_t ctr = 1;
    for (size_t i = 0; i < n; i++) o[i] = (uint8_t) (ctr++ * 37 + 11);
}
static int h_pins(void *c, int pull, char *o, size_t m)
{
    (void) c;
    return snprintf(o, m, "{\"ok\":true,\"pull\":%d}", pull);
}
static const efb_host_t H = {NULL,   h_id,   h_left, h_get,  h_wifi,    h_cfg,     h_file, h_scan,
                             h_test, h_save, h_exit, h_send, h_getpass, h_setpass, h_rand, h_pins};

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

static void unhex(const char *s, uint8_t *o, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        sscanf(s + 2 * i, "%2x", &v);
        o[i] = (uint8_t) v;
    }
}

/* HELLO + AUTH com a senha; devolve 1 se entrou. Deixa o n2 em n2hex. */
static char g_n2[17];
static int login(efb_t *p, const char *pw)
{
    char j[600];
    call(p, EFB_OP_HELLO, "\x01", 1, j, sizeof j);
    char *q = strstr(j, "\"nonce\":\"");
    assert(q);
    uint8_t nonce[8], mac[32];
    unhex(q + 9, nonce, 8);
    efb_hmac_sha256((const uint8_t *) pw, strlen(pw), nonce, 8, mac);
    int op = call(p, EFB_OP_AUTH, mac, 32, j, sizeof j);
    assert(op == (EFB_OP_AUTH | 0x80));
    q = strstr(j, "\"n2\":\"");
    if (q) memcpy(g_n2, q + 6, 16), g_n2[16] = 0;
    return strstr(j, "\"ok\":true") != NULL;
}

int main(void)
{
    static efb_t p;
    char j[600];

    /* vetores conhecidos de SHA-256 e HMAC-SHA256 (FIPS 180-4 e RFC 4231 caso 1) */
    {
        uint8_t o[32], want[32];
        efb_sha256((const uint8_t *) "abc", 3, o);
        unhex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", want, 32);
        assert(!memcmp(o, want, 32));
        uint8_t key[20];
        memset(key, 0x0b, 20);
        efb_hmac_sha256(key, 20, (const uint8_t *) "Hi There", 8, o);
        unhex("b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", want, 32);
        assert(!memcmp(o, want, 32));
    }

    efb_init(&p, &H);

    /* sem autenticar, nada funciona (menos HELLO/AUTH/EXIT) */
    assert(call(&p, EFB_OP_GET, NULL, 0, j, sizeof j) == (EFB_OP_GET | 0x80) && strstr(j, "\"auth\""));
    call(&p, EFB_OP_WIFI, "Casa\0senha1234", 14, j, sizeof j);
    assert(strstr(j, "\"auth\"") && g_wifi_set == 0);
    /* AUTH sem HELLO antes */
    {
        uint8_t z[32] = {0};
        call(&p, EFB_OP_AUTH, z, 32, j, sizeof j);
        assert(strstr(j, "bad_arg"));
    }
    /* senha errada: erro, nonce gasto, sessão segue travada */
    assert(!login(&p, "errada"));
    assert(call(&p, EFB_OP_GET, NULL, 0, j, sizeof j) && strstr(j, "\"auth\""));
    /* senha de fábrica entra */
    assert(login(&p, "echofi"));
    assert(g_n2[0]);
    assert(call(&p, EFB_OP_GET, NULL, 0, j, sizeof j) == (EFB_OP_GET | 0x80) && strstr(j, "\"ok\":true"));
    /* trocar a senha: nova = bytes XOR HMAC(senha, n2 || "pw") */
    {
        uint8_t n2[8], msg[10], ks[32], pl[1 + 10];
        unhex(g_n2, n2, 8);
        memcpy(msg, n2, 8);
        msg[8] = 'p';
        msg[9] = 'w';
        efb_hmac_sha256((const uint8_t *) "echofi", 6, msg, 10, ks);
        const char *np = "nova-senha";
        pl[0] = 10;
        for (int i = 0; i < 10; i++) pl[1 + i] = (uint8_t) (np[i] ^ ks[i]);
        call(&p, EFB_OP_SETPASS, pl, 11, j, sizeof j);
        assert(strstr(j, "\"ok\":true") && !strcmp(g_stored, "nova-senha"));
        /* replay do mesmo pacote: o n2 já mudou, então não vira a mesma senha */
        call(&p, EFB_OP_SETPASS, pl, 11, j, sizeof j);
        assert(strcmp(g_stored, "nova-senha") != 0 || strstr(j, "bad_arg"));
        strcpy(g_stored, "nova-senha");
    }
    /* senha curta e caractere inválido */
    {
        uint8_t pl[4] = {3, 0, 0, 0};
        call(&p, EFB_OP_SETPASS, pl, 4, j, sizeof j);
        assert(strstr(j, "bad_arg"));
    }

    /* sessão nova: a senha de fábrica não vale mais; a nova vale */
    efb_free(&p);
    efb_init(&p, &H);
    assert(!login(&p, "echofi"));
    assert(login(&p, "nova-senha"));

    /* 5 erros travam a sessão */
    efb_init(&p, &H);
    g_exited = 0;
    for (int i = 0; i < EFB_AUTH_TRIES; i++) {
        assert(!login(&p, "x"));
        if (i < EFB_AUTH_TRIES - 1) assert(!g_exited);
    }
    assert(g_exited);
    g_exited = 0;

    /* daqui em diante, os testes dos comandos com a sessão autenticada (senha guardada vazia = fábrica) */
    g_stored[0] = 0;
    efb_init(&p, &H);
    assert(login(&p, "echofi"));

    assert(call(&p, EFB_OP_HELLO, "\x01", 1, j, sizeof j) == (EFB_OP_HELLO | 0x80));
    assert(strstr(j, "\"authed\":true") && strstr(j, "\"proto\":1") && strstr(j, "\"id\":\"T\\\"1\"") &&
           strstr(j, "\"left\":42"));

    assert(call(&p, EFB_OP_GET, NULL, 0, j, sizeof j) == (EFB_OP_GET | 0x80) && !strcmp(j, "{\"ok\":true,\"x\":1}"));

    /* Wi-Fi: ssid\0senha */
    assert(call(&p, EFB_OP_WIFI, "Casa\0senha1234", 14, j, sizeof j) == (EFB_OP_WIFI | 0x80) &&
           !strcmp(j, "{\"ok\":true}"));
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
    uint8_t beg[7] = {EFB_SLOT_KEY,         sizeof data & 255,     sizeof data >> 8,     (uint8_t) crc,
                      (uint8_t) (crc >> 8), (uint8_t) (crc >> 16), (uint8_t) (crc >> 24)};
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
    assert(!strcmp(j, "{\"ok\":true}") && g_file_n == sizeof data && g_file_slot == EFB_SLOT_KEY &&
           !memcmp(g_file, data, sizeof data));

    /* CRC errado não grava */
    g_file_n = 0;
    beg[3] ^= 1;
    call(&p, EFB_OP_FILE_BEGIN, beg, 7, j, sizeof j);
    for (size_t off = 0; off < sizeof data; off += 400) {
        uint8_t fr[2 + 400];
        size_t n = sizeof data - off < 400 ? sizeof data - off : 400;
        fr[0] = (uint8_t) off;
        fr[1] = (uint8_t) (off >> 8);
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

    /* pinos: a puxada é opcional e só pode ser 1 ou 2; sem senha, nada */
    call(&p, EFB_OP_PINS, NULL, 0, j, sizeof j);
    assert(!strcmp(j, "{\"ok\":true,\"pull\":1}"));
    call(&p, EFB_OP_PINS, "\2", 1, j, sizeof j);
    assert(!strcmp(j, "{\"ok\":true,\"pull\":2}"));
    call(&p, EFB_OP_PINS, "\3", 1, j, sizeof j);
    assert(strstr(j, "bad_arg"));
    p.authed = 0;
    call(&p, EFB_OP_PINS, NULL, 0, j, sizeof j);
    assert(strstr(j, "\"ok\":false"));
    p.authed = 1;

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
