/* Teste de PC, SÓ LEITURA, do ar Samsung: handshake DTLS + GET /oic/d +
 * GET /power/vs/0. Nunca envia POST nem comando. Usa o mesmo código do
 * firmware (overlay/echofi/echofi_air.c e echofi_coap.c).
 *
 *   read_air <ip> <porta> <client.pem> <client.key> [di-esperado]
 *
 * Código de saída: 0 = leu, 2 = di diferente do esperado, 1 = erro. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/net_sockets.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/timing.h"

#include "echofi_air.h"

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *b = malloc((size_t) n + 1);
    if (b && fread(b, 1, (size_t) n, f) != (size_t) n) {
        free(b);
        b = NULL;
    }
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

static uint32_t millis(void)
{
    static struct mbedtls_timing_hr_time t;
    static int init;
    if (!init) {
        (void) mbedtls_timing_get_timer(&t, 1);
        init = 1;
    }
    return (uint32_t) mbedtls_timing_get_timer(&t, 0);
}

static void logf_(const char *m, int c) { fprintf(stderr, "[%s] erro -0x%04x\n", m, (unsigned) -c); }

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "uso: %s <ip> <porta> <client.pem> <client.key> [di-esperado]\n", argv[0]);
        return 1;
    }
    char *cert = slurp(argv[3]), *key = slurp(argv[4]);
    if (!cert || !key) return 1;

    mbedtls_net_context net;
    mbedtls_net_init(&net);
    if (mbedtls_net_connect(&net, argv[1], argv[2], MBEDTLS_NET_PROTO_UDP) != 0) {
        fprintf(stderr, "não consegui abrir o socket UDP para %s:%s\n", argv[1], argv[2]);
        return 1;
    }

    echofi_air_cfg_t cfg = {
        .io_ctx = &net,
        .io_send = mbedtls_net_send,
        .io_recv = mbedtls_net_recv,
        .io_recv_timeout = mbedtls_net_recv_timeout,
        .millis = millis,
        .cert_pem = cert,
        .key_pem = key,
        .log = logf_,
    };
    echofi_air_t air;
    if (echofi_air_open(&air, &cfg) != 0) {
        fprintf(stderr, "handshake DTLS falhou (porta do ar errada? certificado fora da ACL?)\n");
        return 1;
    }
    puts("handshake DTLS ok (ECDHE-ECDSA-AES128-GCM-SHA256)");

    int rc = 0;
    char di[37], name[64];
    if (echofi_air_read_info(&air, di, name, sizeof name) == 0) {
        printf("GET /oic/d  -> di=%s nome=\"%s\"\n", di, name);
        if (argc > 5 && strcmp(di, argv[5]) != 0) {
            printf("ATENÇÃO: di esperado %s, este aparelho é outro\n", argv[5]);
            rc = 2;
        }
    } else {
        puts("GET /oic/d  -> falhou");
        rc = 1;
    }
    int p = echofi_air_read_power(&air);
    if (p >= 0) printf("GET /power/vs/0 -> %s\n", p ? "ligado" : "desligado");
    else {
        puts("GET /power/vs/0 -> falhou");
        rc = 1;
    }

    echofi_air_close(&air);
    mbedtls_net_free(&net);
    return rc;
}
