/* Atualização assinada no PC: o mesmo código do firmware (echofi_fw.c e os dois
 * .inc que entram no hal_ota) sobre uma flash e uma conexão de mentira.
 * uso: test_fw <chave 65 bytes|-> <arquivo> [chunk=N] [cut=N] [len=N] [level=N] [trial=1] [bad=N] [drop=N] [busy=1]
 * Saída: "<status> <motivo> applied=<0|1> fs=<ok|changed> flash=<ok|bad>"  */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "../overlay/echofi/echofi_fw.h"

#define OTA_START 0x132000u
#define LFS_BLOCKS_END 0x1E0000u
#define FLASH 0x200000u
#define START_ADR_OF_BK_PARTITION_OTA OTA_START

static uint8_t flash[FLASH];
static const uint8_t *g_key;
static int g_trial, g_bad = -1, g_drop;
static unsigned g_level = 1;
#define ECHOFI_FW_KEY g_key
#define ECHOFI_FW_HAS_KEY (g_key != 0)
#define ECHOFI_FW_LEVEL g_level
#define ECHOFI_FW_TRIAL g_trial

#define CMD_FLASH_WRITE_ENABLE 1
#define CMD_FLASH_ERASE_SECTOR 2
#define CMD_FLASH_SET_PROTECT 3
#define FLASH_PROTECT_NONE 0
#define FLASH_PROTECT_ALL 2
#define GLOBAL_INT_DECLARATION() int irq_
#define GLOBAL_INT_DISABLE() (irq_ = g_irq_off, g_irq_off = 1)
#define GLOBAL_INT_RESTORE() (g_irq_off = irq_)
static int g_irq_off;
static int protected_flash = 1;
static void die(const char *m)
{
    fprintf(stderr, "ERRO DO TESTE: %s\n", m);
    exit(3);
}
static void flash_init(void) {}
static void flash_ctrl(int cmd, void *p)
{
    if (cmd == CMD_FLASH_SET_PROTECT) {
        protected_flash = *(int *) p != FLASH_PROTECT_NONE;
        return;
    }
    if (cmd != CMD_FLASH_ERASE_SECTOR) return;
    /* outra tarefa não pode proteger a flash entre liberar e apagar/gravar */
    if (!g_irq_off) die("apagou com as interrupções ligadas");
    uint32_t a = *(uint32_t *) p;
    if (protected_flash || a % 4096 || a < OTA_START || a >= LFS_BLOCKS_END) die("apagou onde não devia");
    memset(flash + a, 0xff, 4096);
}
static void flash_write(char *d, uint32_t n, uint32_t a)
{
    if (protected_flash || a < OTA_START || a + n > LFS_BLOCKS_END) die("gravou onde não devia");
    if (!g_irq_off || n > 256) die("gravou sem proteção contra outra tarefa");
    if (a == OTA_START && g_drop) {
        g_drop--;
        return;
    } /* escrita ignorada sem erro */
    for (uint32_t i = 0; i < n; i++) flash[a + i] &= (uint8_t) d[i]; /* NOR: só 1 -> 0 */
    if (g_bad >= 0 && a <= OTA_START + g_bad && OTA_START + g_bad < a + n) flash[OTA_START + g_bad] ^= 0x10;
}
static void flash_read(char *d, uint32_t n, uint32_t a) { memcpy(d, flash + a, n); }
static void rtos_delay_milliseconds(int ms) { (void) ms; }
static void *os_malloc(size_t n) { return malloc(n); }
static void os_free(void *p) { free(p); }
static void OTA_IncrementProgress(int n) { (void) n; }
#define addLogAdv(...)                                                                                                 \
    do {                                                                                                               \
    } while (0)

typedef struct {
    char *bodystart, *received;
    int bodylen, contentLength, fd, receivedLenmax;
} http_request_t;
static const uint8_t *net;
static size_t net_len, net_pos, net_chunk = 2048;
static int fake_recv(int fd, char *buf, int max, int flags)
{
    (void) fd;
    (void) flags;
    size_t n = net_len - net_pos;
    if (n > net_chunk) n = net_chunk;
    if (n > (size_t) max) n = max;
    memcpy(buf, net + net_pos, n);
    net_pos += n;
    return (int) n; /* 0 = o outro lado fechou */
}
#define recv fake_recv
#define setsockopt(...) ((void) tv, 0)
#define SOL_SOCKET 0
#define SO_RCVTIMEO 0
static int status = 200;
static const char *reason = "ok";
static int http_rest_error(http_request_t *r, int code, char *msg)
{
    (void) r;
    status = code;
    reason = strdup(msg);
    return 0;
}
static const char *httpMimeTypeJson = "json";
static void http_setup(http_request_t *r, const char *t)
{
    (void) r;
    (void) t;
}
static char body[200];
#define hprintf255(r, ...) snprintf(body, sizeof(body), __VA_ARGS__)
static void poststr(http_request_t *r, const char *s)
{
    (void) r;
    (void) s;
}
static void CFG_IncrementOTACount(void) {}
static void OTA_ResetProgress(void) {}

#include "../overlay/echofi/echofi_ota_hal.inc"
#include "../overlay/echofi/echofi_ota_post.inc"

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) die(path);
    uint8_t *d = malloc(2 * 1024 * 1024);
    *n = fread(d, 1, 2 * 1024 * 1024, f);
    fclose(f);
    return d;
}

int main(int argc, char **argv)
{
    size_t n, kn, cut = 0, declared = 0;
    int busy = 0;
    unsigned need = 0; /* ota=N: the download made by the sensor, asking for version N */
    if (argc < 3) die("uso");
    if (strcmp(argv[1], "-")) {
        g_key = load(argv[1], &kn);
        if (kn != 65) die("chave");
    }
    net = load(argv[2], &n);
    for (int i = 3; i < argc; i++) {
        char *v = strchr(argv[i], '=');
        if (!v) die(argv[i]);
        long x = atol(v + 1);
        if (!strncmp(argv[i], "chunk=", 6)) net_chunk = x;
        else if (!strncmp(argv[i], "cut=", 4)) cut = x;
        else if (!strncmp(argv[i], "len=", 4)) declared = x;
        else if (!strncmp(argv[i], "level=", 6)) g_level = x;
        else if (!strncmp(argv[i], "trial=", 6)) g_trial = x;
        else if (!strncmp(argv[i], "ota=", 4)) need = x;
        else if (!strncmp(argv[i], "bad=", 4)) g_bad = x;
        else if (!strncmp(argv[i], "busy=", 5)) busy = x;
        else if (!strncmp(argv[i], "drop=", 5)) g_drop = x;
        else die(argv[i]);
    }
    /* firmware atual, LittleFS e um pacote antigo pendente na área de OTA */
    for (uint32_t a = 0; a < FLASH; a++) flash[a] = (uint8_t) (a * 7);
    memcpy(flash + OTA_START, "RBL\0", 4);
    static uint8_t before[FLASH];
    memcpy(before, flash, FLASH);

    net_len = cut ? cut : n;
    char rx[2048];
    size_t first = net_chunk < sizeof(rx) ? net_chunk : sizeof(rx);
    if (first > net_len) first = net_len;
    http_request_t r = {.bodystart = (char *) net,
                        .received = rx,
                        .bodylen = (int) first,
                        .contentLength = (int) (declared ? declared : n),
                        .receivedLenmax = sizeof(rx)};
    net_pos = first;
    if (busy && !init_ota(OTA_START)) die("begin");
    if (busy) memcpy(before, flash, FLASH);
    if (need) {
        if (echofi_ota_begin((uint32_t) n, need) != 0) die("begin");
        for (size_t off = 0; off < net_len; off += 4096)
            echofi_ota_data(net + off, (uint32_t) (net_len - off < 4096 ? net_len - off : 4096));
        int why = echofi_ota_end();
        if (why) status = 403, reason = echofi_fw_reason((echofi_fw_err) why);
        else snprintf(body, sizeof(body), "assinatura\":\"ok\"");
    } else {
        http_rest_post_flash(&r, OTA_START, LFS_BLOCKS_END);
    }

    int applied = !memcmp(flash + OTA_START, "RBL\0", 4) && memcmp(flash + OTA_START, before + OTA_START, 96);
    int fs = !memcmp(flash + 0x1D8000, before + 0x1D8000, FLASH - 0x1D8000) && !memcmp(flash, before, OTA_START);
    int good = !applied || !memcmp(flash + OTA_START, net, n);
    if (!busy && (g_fw_sector || !protected_flash)) die("ficou aberto ou sem proteção");
    const char *said = status == 200 ? strstr(body, "assinatura\":\"") : 0;
    printf("%d %s%s applied=%d fs=%s flash=%s\n", status, said ? "" : reason,
           said ? strtok((char *) said + 13, "\"") : "", applied, fs ? "ok" : "changed", good ? "ok" : "bad");
    return 0;
}
