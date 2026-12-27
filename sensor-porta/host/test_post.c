/* Teste do COMANDO (POST /power/vs/0) SÓ contra o ar falso em 127.0.0.1.
 * Recusa qualquer outro endereço: nunca roda contra o ar de verdade.
 *   test_post <porta> <client.pem> <client.key>      (o fake_air precisa estar "on") */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/net_sockets.h"
#include "mbedtls/timing.h"

#include "echofi_air.h"

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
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

int main(int argc, char **argv)
{
    if (argc < 4) return 1;
    char *cert = slurp(argv[2]), *key = slurp(argv[3]);
    if (!cert || !key) return 1;
    mbedtls_net_context net;
    mbedtls_net_init(&net);
    if (mbedtls_net_connect(&net, "127.0.0.1", argv[1], MBEDTLS_NET_PROTO_UDP) != 0) return 1;
    echofi_air_cfg_t cfg = {.io_ctx = &net,
                            .io_send = mbedtls_net_send,
                            .io_recv = mbedtls_net_recv,
                            .io_recv_timeout = mbedtls_net_recv_timeout,
                            .millis = millis,
                            .cert_pem = cert,
                            .key_pem = key};
    echofi_air_t air;
    if (echofi_air_open(&air, &cfg) != 0) {
        puts("FALHOU: handshake");
        return 1;
    }
    int fails = 0;
    if (echofi_air_read_power(&air) != 1) {
        puts("FALHOU: esperava ar ligado");
        fails++;
    }
    if (echofi_air_turn_off(&air) != 0 || !air.sent) {
        puts("FALHOU: turn_off");
        fails++;
    }
    if (echofi_air_read_power(&air) != 0) {
        puts("FALHOU: esperava desligado");
        fails++;
    }
    air.sent = 0;
    if (echofi_air_turn_off(&air) != 0 || air.sent) {
        puts("FALHOU: turn_off com ar já desligado");
        fails++;
    }
    echofi_air_close(&air);
    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
