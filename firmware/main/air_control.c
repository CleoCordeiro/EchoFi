/* Controle LOCAL do ar-condicionado Samsung WindFree (2024, firmware
 * ARA-WW-TP1-24): CoAP sobre DTLS 1.2 (ECDHE-ECDSA-AES128-GCM-SHA256),
 * porta 49154, certificado de cliente autoassinado (RSA 2048) já presente
 * na ACL do aparelho com permissão total. Sem nuvem e sem token.
 *
 *   GET  /power/vs/0  -> CBOR {"x.com.samsung.da.power": "On"|"Off", ...}
 *   POST /power/vs/0  <- CBOR {"x.com.samsung.da.power": "Off"}
 *
 * Detalhes medidos no PC do Cléo (13 e 21/12): depois do handshake o
 * primeiro GET já é aceito; GET é CON com token de 4 bytes, Accept 60
 * (CBOR), até 3 envios de 4 s; POST uma vez, espera até 8 s; a resposta é
 * um mapa CBOR de tamanho indefinido (por isso o parser só procura a
 * chave e lê o texto que vem depois).
 *
 * O certificado do ar NÃO é verificado (a cadeia da Samsung usa SHA-1 e a
 * rede é a de casa); a autenticação que vale é a do aparelho aceitando o
 * nosso certificado de cliente. firmware/certs/client.pem e client.key
 * ficam fora do git (.gitignore). Sem eles o ar é "inalcançável". */
#include "air_control.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

static const char *TAG = "air";

#define POWER_KEY "x.com.samsung.da.power"
#define CBOR_CT   60
#define MAX_PKT   1100

#ifdef ECHOFI_HAS_AIR_CERT
extern const char cert_start[] asm("_binary_client_pem_start");
extern const char key_start[] asm("_binary_client_key_start");

typedef struct {
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context pk;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    int64_t timer_int_us, timer_fin_us, timer_start_us;
} air_conn_t;

/* Timer do DTLS (retransmissão do handshake) com esp_timer. */
static void timer_set(void *ctx, uint32_t int_ms, uint32_t fin_ms)
{
    air_conn_t *c = ctx;
    c->timer_int_us = (int64_t) int_ms * 1000;
    c->timer_fin_us = (int64_t) fin_ms * 1000;
    c->timer_start_us = esp_timer_get_time();
}

static int timer_get(void *ctx)
{
    air_conn_t *c = ctx;
    if (c->timer_fin_us == 0) return -1;
    int64_t el = esp_timer_get_time() - c->timer_start_us;
    if (el >= c->timer_fin_us) return 2;
    if (el >= c->timer_int_us) return 1;
    return 0;
}

static void conn_free(air_conn_t *c)
{
    mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_net_free(&c->net);
    mbedtls_ssl_free(&c->ssl);
    mbedtls_ssl_config_free(&c->conf);
    mbedtls_x509_crt_free(&c->cert);
    mbedtls_pk_free(&c->pk);
    mbedtls_ctr_drbg_free(&c->drbg);
    mbedtls_entropy_free(&c->entropy);
    free(c);
}

static air_conn_t *conn_open(void)
{
    air_conn_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    mbedtls_net_init(&c->net);
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_x509_crt_init(&c->cert);
    mbedtls_pk_init(&c->pk);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);

    static const int suites[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0};
    char port[8];
    snprintf(port, sizeof port, "%d", CONFIG_ECHOFI_AIR_PORT);
    int ret;

    if ((ret = mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy, NULL, 0)) != 0 ||
        (ret = mbedtls_x509_crt_parse(&c->cert, (const unsigned char *) cert_start, strlen(cert_start) + 1)) != 0 ||
        (ret = mbedtls_pk_parse_key(&c->pk, (const unsigned char *) key_start, strlen(key_start) + 1,
                                    NULL, 0, mbedtls_ctr_drbg_random, &c->drbg)) != 0 ||
        (ret = mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0 ||
        (ret = mbedtls_ssl_conf_own_cert(&c->conf, &c->cert, &c->pk)) != 0) {
        ESP_LOGE(TAG, "preparo do TLS falhou: -0x%04x", -ret);
        goto fail;
    }
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
    mbedtls_ssl_conf_ciphersuites(&c->conf, suites);
    mbedtls_ssl_conf_min_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_handshake_timeout(&c->conf, 1000, 8000);
    mbedtls_ssl_conf_read_timeout(&c->conf, 4000);

    if ((ret = mbedtls_ssl_setup(&c->ssl, &c->conf)) != 0) {
        ESP_LOGE(TAG, "ssl_setup: -0x%04x", -ret);
        goto fail;
    }
    mbedtls_ssl_set_mtu(&c->ssl, 1200);
    mbedtls_ssl_set_timer_cb(&c->ssl, c, timer_set, timer_get);

    if ((ret = mbedtls_net_connect(&c->net, config_get()->air_ip, port, MBEDTLS_NET_PROTO_UDP)) != 0) {
        ESP_LOGE(TAG, "UDP para %s:%s falhou: -0x%04x", config_get()->air_ip, port, -ret);
        goto fail;
    }
    mbedtls_ssl_set_bio(&c->ssl, &c->net, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);

    while ((ret = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            ESP_LOGE(TAG, "handshake DTLS falhou: -0x%04x (a porta do ar pode ter mudado)", -ret);
            goto fail;
        }
    }
    return c;
fail:
    conn_free(c);
    return NULL;
}

/* ---- CoAP mínimo (RFC 7252) ---- */

static size_t put_opt(uint8_t *p, int *last, int num, const uint8_t *val, size_t len)
{
    /* delta e tamanho cabem em um nibble neste uso (< 13). */
    p[0] = (uint8_t) (((num - *last) << 4) | len);
    memcpy(p + 1, val, len);
    *last = num;
    return 1 + len;
}

/* Monta GET (payload==NULL) ou POST de /power/vs/0. Devolve o tamanho. */
static size_t coap_build(uint8_t *buf, uint16_t mid, const uint8_t token[4],
                         const uint8_t *payload, size_t plen)
{
    size_t n = 0;
    buf[n++] = 0x40 | 4;                       /* ver 1, CON, TKL 4 */
    buf[n++] = payload ? 2 : 1;                /* POST=0.02, GET=0.01 */
    buf[n++] = mid >> 8;
    buf[n++] = mid & 0xff;
    memcpy(buf + n, token, 4);
    n += 4;
    int last = 0;
    n += put_opt(buf + n, &last, 11, (const uint8_t *) "power", 5);
    n += put_opt(buf + n, &last, 11, (const uint8_t *) "vs", 2);
    n += put_opt(buf + n, &last, 11, (const uint8_t *) "0", 1);
    const uint8_t ct = CBOR_CT;
    if (payload) n += put_opt(buf + n, &last, 12, &ct, 1); /* Content-Format */
    n += put_opt(buf + n, &last, 17, &ct, 1);              /* Accept */
    if (payload) {
        buf[n++] = 0xFF;
        memcpy(buf + n, payload, plen);
        n += plen;
    }
    return n;
}

/* Faz CoAP request e devolve o payload da resposta em out (código em
 * *code, formato 0.dd -> classe*32+dd). Retorna tamanho do payload ou -1. */
static int coap_request(air_conn_t *c, const uint8_t *payload, size_t plen,
                        int tries, uint8_t *out, size_t out_max, int *code)
{
    uint8_t req[MAX_PKT], rsp[MAX_PKT], token[4];
    uint16_t mid = (uint16_t) esp_random();
    esp_fill_random(token, 4);
    size_t rlen = coap_build(req, mid, token, payload, plen);

    for (int t = 0; t < tries; t++) {
        if (mbedtls_ssl_write(&c->ssl, req, rlen) < 0) return -1;

        /* até 2 leituras de 4 s por envio (a resposta pode vir separada) */
        for (int w = 0; w < 2; w++) {
            int n = mbedtls_ssl_read(&c->ssl, rsp, sizeof rsp);
            if (n == MBEDTLS_ERR_SSL_TIMEOUT) break;
            if (n < 4) return -1;

            int type = (rsp[0] >> 4) & 3, tkl = rsp[0] & 0x0f, cls = rsp[1];
            uint16_t rmid = (rsp[2] << 8) | rsp[3];
            if (cls == 0) {              /* vazio: ACK da nossa CON ou ping */
                if (type == 2 && rmid == mid) { w = -1; /* resposta separada vem a seguir */ }
                continue;
            }
            if (tkl != 4 || n < 8 || memcmp(rsp + 4, token, 4) != 0) continue; /* de outro pedido */
            if (type == 0) {             /* resposta CON: precisa de ACK */
                uint8_t ack[4] = {0x60, 0, rsp[2], rsp[3]};
                mbedtls_ssl_write(&c->ssl, ack, sizeof ack);
            }
            /* pula as options até o marcador 0xFF */
            size_t i = 8;
            while (i < (size_t) n && rsp[i] != 0xFF) {
                int d = rsp[i] >> 4, l = rsp[i] & 0x0f;
                i++;
                if (d == 13) i++; else if (d == 14) i += 2;
                if (l == 13) { l = rsp[i] + 13; i++; } else if (l == 14) { l = ((rsp[i] << 8) | rsp[i + 1]) + 269; i += 2; }
                i += l;
            }
            *code = ((rsp[1] >> 5) * 100) + (rsp[1] & 0x1f); /* 2.05 -> 205 */
            if (i < (size_t) n && rsp[i] == 0xFF) {
                size_t pl = n - (i + 1);
                if (pl > out_max) pl = out_max;
                memcpy(out, rsp + i + 1, pl);
                return (int) pl;
            }
            return 0;
        }
    }
    return -1;
}

/* Procura "x.com.samsung.da.power" no CBOR e devolve 1 (On), 0 (Off), -1. */
static int parse_power(const uint8_t *p, size_t n)
{
    const size_t klen = strlen(POWER_KEY);
    for (size_t i = 0; i + klen + 2 < n; i++) {
        if (p[i] == (0x60 | klen) && memcmp(p + i + 1, POWER_KEY, klen) == 0) {
            const uint8_t *v = p + i + 1 + klen;
            if (v[0] == 0x62 && memcmp(v + 1, "On", 2) == 0) return 1;
            if (v[0] == 0x63 && memcmp(v + 1, "Off", 3) == 0) return 0;
        }
    }
    return -1;
}

static air_power_t read_power(air_conn_t *c)
{
    uint8_t body[256];
    int code = 0;
    int n = coap_request(c, NULL, 0, 3, body, sizeof body, &code);
    if (n < 0 || code != 205) {
        ESP_LOGW(TAG, "GET /power/vs/0 falhou (n=%d, código %d.%02d)", n, code / 100, code % 100);
        return AIR_ERROR;
    }
    int p = parse_power(body, n);
    return p < 0 ? AIR_ERROR : (p ? AIR_ON : AIR_OFF);
}

air_power_t air_get_power(void)
{
    air_conn_t *c = conn_open();
    if (!c) return AIR_ERROR;
    air_power_t p = read_power(c);
    ESP_LOGI(TAG, "ar: %s", p == AIR_ON ? "ligado" : p == AIR_OFF ? "desligado" : "?");
    conn_free(c);
    return p;
}

bool air_turn_off(void)
{
    air_conn_t *c = conn_open();
    if (!c) return false;

    /* {"x.com.samsung.da.power": "Off"} em CBOR */
    uint8_t cbor[2 + 22 + 4];
    size_t n = 0;
    cbor[n++] = 0xA1;
    cbor[n++] = 0x60 | strlen(POWER_KEY);
    memcpy(cbor + n, POWER_KEY, strlen(POWER_KEY));
    n += strlen(POWER_KEY);
    cbor[n++] = 0x63;
    memcpy(cbor + n, "Off", 3);
    n += 3;

    uint8_t body[256];
    int code = 0;
    int r = coap_request(c, cbor, n, 1, body, sizeof body, &code);
    bool ok = false;
    if (r >= 0 && code >= 200 && code < 300) {
        for (int i = 0; i < 3 && !ok; i++) { /* confirma lendo de volta */
            vTaskDelay(pdMS_TO_TICKS(1000));
            ok = (read_power(c) == AIR_OFF);
        }
    } else {
        ESP_LOGW(TAG, "POST /power/vs/0 falhou (r=%d, código %d.%02d)", r, code / 100, code % 100);
    }
    ESP_LOGI(TAG, "desligar o ar: %s", ok ? "confirmado" : "NÃO confirmado");
    conn_free(c);
    return ok;
}

#else /* sem certificado */

air_power_t air_get_power(void)
{
    ESP_LOGW(TAG, "sem firmware/certs/client.pem e client.key: ar tratado como inalcançável");
    return AIR_ERROR;
}

bool air_turn_off(void)
{
    ESP_LOGW(TAG, "sem certificado do cliente: não desligo o ar");
    return false;
}

#endif
