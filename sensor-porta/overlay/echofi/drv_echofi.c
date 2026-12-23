/* Driver EchoFi (fase 0): só mostra que o DTLS/CoAP do ar cabe e roda no
 * BK7231N. Comandos:
 *   EchoFiHeap                      heap livre agora
 *   EchoFiAirRead <ip> [porta]      handshake DTLS + GET /oic/d + GET /power/vs/0
 * O certificado do ar vem de /echofi/client.pem e /echofi/client.key no
 * LittleFS. Nunca envia POST. A leitura roda numa tarefa própria (pilha
 * grande) e escreve o resultado no log, com o heap livre em cada etapa. */
#include "../../new_common.h"
#include "../../new_pins.h"
#include "../../new_cfg.h"
#include "../../cmnds/cmd_public.h"
#include "../../logging/logging.h"
#include "../drv_local.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "echofi_air.h"

/* Entropia: o gerador de números aleatórios do chip (bk_rand), não srand(tempo). */
extern int bk_rand(void);
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void) data;
    for (size_t i = 0; i < len; i++) output[i] = (unsigned char) (bk_rand() >> 3);
    *olen = len;
    return 0;
}

static uint32_t millis_(void) { return (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS); }

static int net_send(void *ctx, const unsigned char *buf, size_t len)
{
    int r = send(*(int *) ctx, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static int net_recv_timeout(void *ctx, unsigned char *buf, size_t len, uint32_t ms)
{
    int fd = *(int *) ctx;
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(fd, &rs);
    int s = select(fd + 1, &rs, NULL, NULL, ms ? &tv : NULL);
    if (s == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    if (s < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    int r = recv(fd, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

static int net_recv(void *ctx, unsigned char *buf, size_t len)
{
    return net_recv_timeout(ctx, buf, len, 0);
}

static void air_log(const char *m, int code)
{
    ADDLOG_ERROR(LOG_FEATURE_GENERAL, "EchoFi: %s falhou -0x%04x", m, (unsigned) -code);
}

static char g_ip[16];
static int g_port = 49154;
static volatile int g_busy;

static void air_read_task(beken_thread_arg_t arg)
{
    (void) arg;
    size_t h0 = xPortGetFreeHeapSize();
    byte *cert = LFS_ReadFile("/echofi/client.pem");
    byte *key = LFS_ReadFile("/echofi/client.key");
    if (!cert || !key) {
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "EchoFi: faltam /echofi/client.pem e /echofi/client.key no LittleFS");
        goto out;
    }
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(g_port)};
    a.sin_addr.s_addr = inet_addr(g_ip);
    if (fd < 0 || connect(fd, (struct sockaddr *) &a, sizeof a) != 0) {
        ADDLOG_ERROR(LOG_FEATURE_GENERAL, "EchoFi: socket UDP para %s:%d falhou", g_ip, g_port);
        if (fd >= 0) close(fd);
        goto out;
    }
    echofi_air_cfg_t cfg = {.io_ctx = &fd, .io_send = net_send, .io_recv = net_recv,
                            .io_recv_timeout = net_recv_timeout, .millis = millis_,
                            .cert_pem = (const char *) cert, .key_pem = (const char *) key,
                            .log = air_log};
    static echofi_air_t air; /* ~grande: fora da pilha */
    uint32_t t0 = millis_();
    if (echofi_air_open(&air, &cfg) == 0) {
        size_t h1 = xPortGetFreeHeapSize();
        char di[37], nome[48];
        int info = echofi_air_read_info(&air, di, nome, sizeof nome);
        int p = echofi_air_read_power(&air);
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: handshake %u ms; heap livre %u -> %u (DTLS ativo usa %u)",
                    (unsigned) (millis_() - t0), (unsigned) h0, (unsigned) h1, (unsigned) (h0 - h1));
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: /oic/d %s di=%s nome=%s; /power/vs/0 %s",
                    info == 0 ? "ok" : "falhou", info == 0 ? di : "-", info == 0 ? nome : "-",
                    p < 0 ? "falhou" : (p ? "ligado" : "desligado"));
        echofi_air_close(&air);
    }
    close(fd);
out:
    free(cert);
    free(key);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: heap livre no fim %u (início %u)",
                (unsigned) xPortGetFreeHeapSize(), (unsigned) h0);
    g_busy = 0;
    rtos_delete_thread(NULL);
}

static commandResult_t CMD_AirRead(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_CheckArgsCountAndPrintWarning(cmd, 1)) return CMD_RES_NOT_ENOUGH_ARGUMENTS;
    if (g_busy) return CMD_RES_ERROR;
    strncpy(g_ip, Tokenizer_GetArg(0), sizeof g_ip - 1);
    g_ip[sizeof g_ip - 1] = 0;
    g_port = Tokenizer_GetArgsCount() > 1 ? Tokenizer_GetArgInteger(1) : 49154;
    g_busy = 1;
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiAir",
                           (beken_thread_function_t) air_read_task, 8192, 0) != kNoErr) {
        g_busy = 0;
        return CMD_RES_ERROR;
    }
    return CMD_RES_OK;
}

static commandResult_t CMD_Heap(const void *context, const char *cmd, const char *args, int flags)
{
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: heap livre %u", (unsigned) xPortGetFreeHeapSize());
    return CMD_RES_OK;
}

void EchoFi_Init(void)
{
    CMD_RegisterCommand("EchoFiHeap", CMD_Heap, NULL);
    CMD_RegisterCommand("EchoFiAirRead", CMD_AirRead, NULL);
}

void EchoFi_OnEverySecond(void) {}

#endif
