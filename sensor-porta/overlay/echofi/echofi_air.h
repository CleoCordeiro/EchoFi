/* Cliente CoAP sobre DTLS 1.2 do ar Samsung WindFree (porta 49154),
 * ECDHE-ECDSA-AES128-GCM-SHA256, certificado de cliente autoassinado.
 * Só leitura nesta fase: /oic/d (di, nome) e /power/vs/0 (ligado/desligado).
 *
 * A E/S (socket UDP, relógio) é injetada por quem usa: o firmware passa
 * lwip, o teste de PC passa sockets POSIX/Winsock. mbedTLS 2.28.x. */
#ifndef ECHOFI_AIR_H
#define ECHOFI_AIR_H

#include <stddef.h>
#include <stdint.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

typedef struct {
    void *io_ctx;                         /* passado às funções abaixo */
    mbedtls_ssl_send_t *io_send;
    mbedtls_ssl_recv_t *io_recv;
    mbedtls_ssl_recv_timeout_t *io_recv_timeout;
    uint32_t (*millis)(void);             /* relógio monotônico em ms */
    const char *cert_pem;                 /* certificado de cliente (PEM) */
    const char *key_pem;                  /* chave privada (PEM) */
    void (*log)(const char *msg, int code); /* opcional */
    void (*sleep_ms)(uint32_t ms);       /* opcional: espera entre conferências */
} echofi_air_cfg_t;

typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context pk;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    struct { uint32_t (*millis)(void); uint32_t start, int_ms, fin_ms; } timer;
    const echofi_air_cfg_t *cfg;
    uint16_t next_mid;
    const char *step; /* último passo que falhou (texto fixo), NULL = nenhum */
    int code;         /* dele: código do mbedTLS (<0), código CoAP (>0) ou 0 */
    int sent;         /* 1 = um comando foi enviado nesta conversa */
} echofi_air_t;

/* Faz o handshake. 0 = ok, <0 = código do mbedTLS (ou -1 de uso). */
int echofi_air_open(echofi_air_t *a, const echofi_air_cfg_t *cfg);
void echofi_air_close(echofi_air_t *a);

/* GET de um caminho; o payload CBOR vai para out. Devolve o tamanho do
 * payload (>= 0) ou < 0 em erro; *code = código CoAP (205 = 2.05). */
int echofi_air_get(echofi_air_t *a, const char *const *path, int nseg,
                   uint8_t *out, size_t out_max, int *code);

/* GET /oic/d: copia di e nome (se achar). 0 = ok. */
int echofi_air_read_info(echofi_air_t *a, char di[37], char *name, size_t name_max);

/* GET /power/vs/0: 1 = ligado, 0 = desligado, <0 = erro. */
int echofi_air_read_power(echofi_air_t *a);

/* ATENÇÃO: manda comando ao ar. POST /power/vs/0 (uma vez só, nunca repete).
 * 0 = ok. O firmware só chega aqui por echofi_air_turn_off, quando a regra da
 * porta manda; o teste de PC só o usa contra o ar falso em 127.0.0.1. */
int echofi_air_set_power(echofi_air_t *a, int on);

/* Lê o estado; se ligado, desliga (um POST só) e confere até ECHOFI_CONFIRM_TRIES vezes, mesmo
 * que a resposta do POST se perca. 0 = a leitura confirmou desligado, <0 = não confirmou (ver
 * step e code). Não manda nada se o ar já estiver desligado. */
#define ECHOFI_CONFIRM_TRIES 5
int echofi_air_turn_off(echofi_air_t *a);

#endif
