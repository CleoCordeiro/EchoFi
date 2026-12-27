/* CoAP/CBOR mínimo para falar com o ar Samsung (OCF). Sem E/S e sem
 * dependências além da libc: o mesmo arquivo compila no firmware (BK7231N)
 * e no teste de PC. Portado de air_control.c (branch esp32-legado). */
#ifndef ECHOFI_COAP_H
#define ECHOFI_COAP_H

#include <stddef.h>
#include <stdint.h>

#define ECHOFI_COAP_TOKEN_LEN 4
#define ECHOFI_CBOR_CT 60 /* application/cbor */

/* Monta um GET confirmável (CON) do caminho dado (segmentos separados),
 * Accept CBOR. Devolve o tamanho escrito, ou 0 se não couber em max. */
size_t echofi_coap_build_get(uint8_t *buf, size_t max, uint16_t mid,
                             const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                             const char *const *path, int nseg);

typedef enum {
    ECHOFI_RSP_BAD = -1,     /* datagrama inválido ou de outro pedido */
    ECHOFI_RSP_EMPTY_ACK = 0,/* ACK vazio: a resposta vem separada */
    ECHOFI_RSP_DATA = 1      /* resposta com token certo */
} echofi_rsp_kind_t;

typedef struct {
    int code;                /* 2.05 -> 205 */
    int needs_ack;           /* resposta CON: responder com ACK */
    uint16_t mid;
    const uint8_t *payload;  /* aponta para dentro do datagrama */
    size_t payload_len;
} echofi_rsp_t;

/* Interpreta um datagrama recebido. mid/token são os do pedido enviado. */
echofi_rsp_kind_t echofi_coap_parse(const uint8_t *d, size_t n, uint16_t req_mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                                    echofi_rsp_t *out);

/* ACK vazio (4 bytes) para uma resposta CON. */
void echofi_coap_build_ack(uint8_t out[4], uint16_t mid);

/* CBOR do ar: o mapa vem com tamanho indefinido, então só procuramos a
 * chave no fluxo de bytes e lemos o texto que vem depois. */
int echofi_cbor_find_text(const uint8_t *p, size_t n, const char *key,
                          char *out, size_t out_max);

/* "x.com.samsung.da.power": 1 = On, 0 = Off, -1 = não achou. */
int echofi_parse_power(const uint8_t *p, size_t n);


/* POST /power/vs/0 com CBOR {"x.com.samsung.da.power": "On"|"Off"}.
 * CON, token de 4 bytes, Content-Format e Accept CBOR. 0 se não couber. */
size_t echofi_coap_build_post_power(uint8_t *buf, size_t max, uint16_t mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN], int on);

/* Descoberta OCF: GET /oic/res?rt=<rt>, NON, token de 8 bytes. 0 se não couber.
 * RT_AC: só ar-condicionado responde, mas sem a porta. RT_DOXM: qualquer aparelho, com a porta. */
#define ECHOFI_RT_AC "oic.d.airconditioner"
#define ECHOFI_RT_DOXM "oic.r.doxm"
size_t echofi_ocf_build_discovery(uint8_t *buf, size_t max, uint16_t mid, const uint8_t token[8],
                                  const char *rt);

/* Resposta de descoberta (qualquer token): extrai di e porta segura (0 = veio sem porta).
 * 0 = ok, -1 = não é uma resposta de aparelho. */
int echofi_ocf_parse_discovery(const uint8_t *d, size_t n, char di[37], uint16_t *port);

/* 1 se a resposta CBOR de GET /oic/d declara o tipo "oic.d.airconditioner". */
int echofi_oic_is_ac(const uint8_t *payload, size_t n);

#endif
