/* "Ar falso" para testar sem tocar no ar de verdade: servidor DTLS 1.2
 * (ECDHE-ECDSA-AES128-GCM-SHA256) que responde GET /oic/d e GET /power/vs/0.
 * Exige certificado de cliente, como o ar. Só para testes de bancada.
 *
 *   fake_air <porta> <server.pem> <server.key> [on|off] [n] [mudo]
 * n = depois do POST, ainda responde "On" nas próximas n leituras; mudo = não responde o POST. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/timing.h"
#include "mbedtls/x509_crt.h"

#define DI "e296de9c-34bf-e69a-6e16-e728c87fef44"

static int g_stale, g_left, g_mute;

static size_t reply(uint8_t *o, const uint8_t *rq, size_t n, int *pon)
{
    int on = *pon;
    size_t k = 0;
    uint8_t tkl = rq[0] & 0x0f;
    o[k++] = 0x60 | tkl; /* ACK piggyback */
    if (rq[1] == 2) { /* POST: só vale em /power/vs/0; muda o estado e responde 2.04 */
        for (size_t i = 4; i + 2 < n; i++) {
            if (rq[i] == 0x62 && rq[i + 1] == 'O' && rq[i + 2] == 'n') *pon = 1;
            if (rq[i] == 0x63 && rq[i + 1] == 'O' && rq[i + 2] == 'f') *pon = 0;
        }
        fprintf(stderr, "POST recebido -> ar %s\n", *pon ? "ligado" : "desligado");
        g_left = g_stale;
        if (g_mute) return 0;
        o[k++] = 0x44;
        o[k++] = rq[2];
        o[k++] = rq[3];
        memcpy(o + k, rq + 4, tkl);
        k += tkl;
        return k;
    }
    o[k++] = 0x45; /* 2.05 */
    o[k++] = rq[2];
    o[k++] = rq[3];
    memcpy(o + k, rq + 4, tkl);
    k += tkl;
    o[k++] = 0xc1;
    o[k++] = 60; /* Content-Format CBOR */
    o[k++] = 0xff;
    o[k++] = 0xbf;
    int is_d = 0, is_p = 0;
    for (size_t i = 4; i + 1 < n; i++) {
        if (rq[i] == 'd' && i + 1 <= n && (rq[i - 1] & 0x0f) == 1) is_d = 1;
        if (i + 4 < n && memcmp(rq + i, "power", 5) == 0) is_p = 1;
    }
    if (is_p) {
        if (g_left > 0) {
            g_left--;
            on = 1;
        }
        o[k++] = 0x76;
        memcpy(o + k, "x.com.samsung.da.power", 22);
        k += 22;
        if (on) {
            o[k++] = 0x62;
            memcpy(o + k, "On", 2);
            k += 2;
        } else {
            o[k++] = 0x63;
            memcpy(o + k, "Off", 3);
            k += 3;
        }
    } else if (is_d) {
        o[k++] = 0x62;
        o[k++] = 'd';
        o[k++] = 'i';
        o[k++] = 0x78;
        o[k++] = 36;
        memcpy(o + k, DI, 36);
        k += 36;
        o[k++] = 0x61;
        o[k++] = 'n';
        o[k++] = 0x6a;
        memcpy(o + k, "Ar Falso 1", 10);
        k += 10;
    }
    o[k++] = 0xff;
    return k;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "uso: %s <porta> <server.pem> <server.key> [on|off]\n", argv[0]);
        return 1;
    }
    int on = !(argc > 4 && strcmp(argv[4], "off") == 0);

    g_stale = argc > 5 ? atoi(argv[5]) : 0;
    g_mute = argc > 6 && !strcmp(argv[6], "mudo");

    mbedtls_net_context lis, cli;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt crt;
    mbedtls_pk_context pk;
    mbedtls_entropy_context ent;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_net_init(&lis);
    mbedtls_net_init(&cli);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&pk);
    mbedtls_entropy_init(&ent);
    mbedtls_ctr_drbg_init(&drbg);

    int r = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, (const unsigned char *) "fa", 2);
    r |= mbedtls_x509_crt_parse_file(&crt, argv[2]);
    r |= mbedtls_pk_parse_keyfile(&pk, argv[3], NULL);
    r |= mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if (r) {
        fprintf(stderr, "init falhou\n");
        return 1;
    }
    static const int suites[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0};
    mbedtls_ssl_conf_ciphersuites(&conf, suites);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_own_cert(&conf, &crt, &pk);
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_OPTIONAL); /* exige que envie; não valida cadeia */
    mbedtls_ssl_conf_dtls_cookies(&conf, NULL, NULL, NULL);
    if (mbedtls_net_bind(&lis, "127.0.0.1", argv[1], MBEDTLS_NET_PROTO_UDP) != 0) {
        fprintf(stderr, "bind falhou\n");
        return 1;
    }
    fprintf(stderr, "ar falso na porta %s (%s)\n", argv[1], on ? "ligado" : "desligado");

    for (;;) {
        unsigned char ip[16];
        size_t il;
        mbedtls_net_free(&cli);
        if (mbedtls_net_accept(&lis, &cli, ip, sizeof ip, &il) != 0) continue;
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_init(&ssl);
        if (mbedtls_ssl_setup(&ssl, &conf) != 0) continue;
        mbedtls_ssl_set_bio(&ssl, &cli, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
        static mbedtls_timing_delay_context td;
        mbedtls_ssl_set_timer_cb(&ssl, &td, mbedtls_timing_set_delay, mbedtls_timing_get_delay);
        mbedtls_ssl_conf_read_timeout(&conf, 20000); /* o sensor espera 4 s por uma resposta que se perdeu */
        while ((r = mbedtls_ssl_handshake(&ssl)) == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {}
        if (r) {
            fprintf(stderr, "handshake falhou -0x%04x\n", (unsigned) -r);
            continue;
        }
        if (mbedtls_ssl_get_peer_cert(&ssl) == NULL) {
            fprintf(stderr, "cliente sem certificado: recusado\n");
            continue;
        }
        fprintf(stderr, "handshake ok: %s\n", mbedtls_ssl_get_ciphersuite(&ssl));
        uint8_t rq[256], rs[256];
        int n;
        while ((n = mbedtls_ssl_read(&ssl, rq, sizeof rq)) > 0) {
            size_t k = reply(rs, rq, (size_t) n, &on);
            if (k) mbedtls_ssl_write(&ssl, rs, k);
        }
    }
}
