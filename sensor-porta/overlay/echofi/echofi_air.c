#include "echofi_air.h"

#include <string.h>

#include "echofi_coap.h"

#define MAX_PKT 512

#define REPLY_MS 4000 /* wait for the response after each send */
#define HANDSHAKE_MIN_MS 1000 /* DTLS retransmission: first and longest wait */
#define HANDSHAKE_MAX_MS 8000
#define DTLS_MTU 1200

static void log_(echofi_air_t *a, const char *m, int c)
{
    a->step = m;
    a->code = c;
    if (a->cfg && a->cfg->log) a->cfg->log(m, c);
}

/* DTLS timer (handshake retransmission). */
static void timer_set(void *p, uint32_t int_ms, uint32_t fin_ms)
{
    echofi_air_t *a = p;
    a->timer.int_ms = int_ms;
    a->timer.fin_ms = fin_ms;
    if (fin_ms) a->timer.start = a->timer.millis();
}

static int timer_get(void *p)
{
    echofi_air_t *a = p;
    if (a->timer.fin_ms == 0) return -1;
    uint32_t e = a->timer.millis() - a->timer.start;
    if (e >= a->timer.fin_ms) return 2;
    if (e >= a->timer.int_ms) return 1;
    return 0;
}

void echofi_air_close(echofi_air_t *a)
{
    mbedtls_ssl_close_notify(&a->ssl);
    mbedtls_ssl_free(&a->ssl);
    mbedtls_ssl_config_free(&a->conf);
    mbedtls_x509_crt_free(&a->cert);
    mbedtls_pk_free(&a->pk);
    mbedtls_ctr_drbg_free(&a->drbg);
    mbedtls_entropy_free(&a->entropy);
}

/* Random generator, our client certificate and key. 0 = ok, otherwise the mbedTLS error. */
static int load_credentials(echofi_air_t *a, const echofi_air_cfg_t *cfg)
{
    int ret;
    if ((ret = mbedtls_ctr_drbg_seed(&a->drbg, mbedtls_entropy_func, &a->entropy, (const unsigned char *) "echofi",
                                     6)) != 0) {
        log_(a, "drbg", ret);
        return ret;
    }
    if ((ret = mbedtls_x509_crt_parse(&a->cert, (const unsigned char *) cfg->cert_pem, strlen(cfg->cert_pem) + 1)) !=
        0) {
        log_(a, "cert", ret);
        return ret;
    }
    if ((ret = mbedtls_pk_parse_key(&a->pk, (const unsigned char *) cfg->key_pem, strlen(cfg->key_pem) + 1, NULL, 0)) !=
        0) {
        log_(a, "key", ret);
        return ret;
    }
    return 0;
}

static int setup_dtls(echofi_air_t *a, const echofi_air_cfg_t *cfg)
{
    static const int suites[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0};
    int ret;
    if ((ret = mbedtls_ssl_config_defaults(&a->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0 ||
        (ret = mbedtls_ssl_conf_own_cert(&a->conf, &a->cert, &a->pk)) != 0) {
        log_(a, "conf", ret);
        return ret;
    }
    /* The air conditioner certificate is NOT verified (Samsung's chain uses SHA-1 and the network
     * is the home one); what matters is the air conditioner accepting our client certificate. */
    mbedtls_ssl_conf_authmode(&a->conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&a->conf, mbedtls_ctr_drbg_random, &a->drbg);
    mbedtls_ssl_conf_ciphersuites(&a->conf, suites);
    mbedtls_ssl_conf_min_version(&a->conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_max_version(&a->conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_handshake_timeout(&a->conf, HANDSHAKE_MIN_MS, HANDSHAKE_MAX_MS);
    mbedtls_ssl_conf_read_timeout(&a->conf, REPLY_MS);

    if ((ret = mbedtls_ssl_setup(&a->ssl, &a->conf)) != 0) {
        log_(a, "setup", ret);
        return ret;
    }
    mbedtls_ssl_set_mtu(&a->ssl, DTLS_MTU);
    mbedtls_ssl_set_timer_cb(&a->ssl, a, timer_set, timer_get);
    mbedtls_ssl_set_bio(&a->ssl, cfg->io_ctx, cfg->io_send, cfg->io_recv, cfg->io_recv_timeout);
    return 0;
}

static int handshake(echofi_air_t *a)
{
    int ret;
    while ((ret = mbedtls_ssl_handshake(&a->ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            log_(a, "handshake", ret);
            return ret;
        }
    }
    return 0;
}

int echofi_air_open(echofi_air_t *a, const echofi_air_cfg_t *cfg)
{
    memset(a, 0, sizeof *a);
    a->cfg = cfg;
    a->timer.millis = cfg->millis;
    mbedtls_ssl_init(&a->ssl);
    mbedtls_ssl_config_init(&a->conf);
    mbedtls_x509_crt_init(&a->cert);
    mbedtls_pk_init(&a->pk);
    mbedtls_entropy_init(&a->entropy);
    mbedtls_ctr_drbg_init(&a->drbg);

    int ret = load_credentials(a, cfg);
    if (ret == 0) ret = setup_dtls(a, cfg);
    if (ret == 0) ret = handshake(a);
    if (ret != 0) {
        echofi_air_close(a);
        return ret;
    }
    a->next_mid = (uint16_t) (a->timer.millis() * 2654435761u >> 8);
    return 0;
}

/* Sends req and waits for the response with our token. tries = sends (GET: 3; POST: 1, so a command
 * is never repeated). A datagram from another request and WANT_READ (retransmission from the air
 * conditioner, repeated record) are not errors: keep reading until the deadline. */
static int exchange(echofi_air_t *a, const uint8_t *req, size_t rlen, uint16_t mid, const uint8_t *token, int tries,
                    uint8_t *out, size_t out_max, int *code)
{
    uint8_t rsp[MAX_PKT];
    for (int t = 0; t < tries; t++) {
        int n = mbedtls_ssl_write(&a->ssl, req, rlen);
        if (n < 0) {
            log_(a, "envio", n);
            return -1;
        }
        uint32_t t0 = a->timer.millis();
        int acked = 0;
        while (a->timer.millis() - t0 < REPLY_MS) {
            n = mbedtls_ssl_read(&a->ssl, rsp, sizeof rsp);
            if (n == MBEDTLS_ERR_SSL_TIMEOUT) break;
            if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (n <= 0) {
                log_(a, "leitura", n);
                return -1;
            }
            echofi_rsp_t r;
            echofi_rsp_kind_t k = echofi_coap_parse(rsp, (size_t) n, mid, token, &r);
            if (k == ECHOFI_RSP_EMPTY_ACK && !acked) {
                acked = 1;
                t0 = a->timer.millis();
            } /* comes next */
            if (k != ECHOFI_RSP_DATA) continue;
            if (r.needs_ack) {
                uint8_t ack[4];
                echofi_coap_build_ack(ack, r.mid);
                mbedtls_ssl_write(&a->ssl, ack, sizeof ack);
            }
            *code = r.code;
            size_t pl = r.payload_len > out_max ? out_max : r.payload_len;
            if (pl) memcpy(out, r.payload, pl);
            return (int) pl;
        }
    }
    log_(a, "sem resposta", 0);
    return -1;
}

int echofi_air_get(echofi_air_t *a, const char *const *path, int nseg, uint8_t *out, size_t out_max, int *code)
{
    uint8_t req[64], token[ECHOFI_COAP_TOKEN_LEN];
    uint16_t mid = a->next_mid++;
    if (mbedtls_ctr_drbg_random(&a->drbg, token, sizeof token) != 0) return -1;
    size_t rlen = echofi_coap_build_get(req, sizeof req, mid, token, path, nseg);
    if (rlen == 0) return -1;
    return exchange(a, req, rlen, mid, token, 3, out, out_max, code);
}

int echofi_air_set_power(echofi_air_t *a, int on)
{
    uint8_t req[96], token[ECHOFI_COAP_TOKEN_LEN], body[64];
    uint16_t mid = a->next_mid++;
    int code = 0;
    if (mbedtls_ctr_drbg_random(&a->drbg, token, sizeof token) != 0) return -1;
    size_t rlen = echofi_coap_build_post_power(req, sizeof req, mid, token, on);
    if (rlen == 0) return -1;
    a->sent = 1;
    int n = exchange(a, req, rlen, mid, token, 1, body, sizeof body, &code);
    if (n < 0) return -1;
    if (code == 204 || code == 205) return 0; /* 2.04 Changed (or 2.05) */
    log_(a, "comando recusado", code);
    return -1;
}

int echofi_air_read_info(echofi_air_t *a, char di[37], char *name, size_t name_max)
{
    static const char *const path[] = {"oic", "d"};
    uint8_t body[384];
    int code = 0;
    int n = echofi_air_get(a, path, 2, body, sizeof body, &code);
    if (n < 0 || code != 205) return -1;
    if (echofi_cbor_find_text(body, (size_t) n, "di", di, 37) != 36) return -1;
    if (name && name_max) {
        if (echofi_cbor_find_text(body, (size_t) n, "n", name, name_max) < 0) name[0] = 0;
    }
    return 0;
}

int echofi_air_read_power(echofi_air_t *a)
{
    static const char *const path[] = {"power", "vs", "0"};
    uint8_t body[256];
    int code = 0;
    int n = echofi_air_get(a, path, 3, body, sizeof body, &code);
    if (n < 0) return -1;
    int p = code == 205 ? echofi_parse_power(body, (size_t) n) : -1;
    if (p < 0) log_(a, "estado ilegivel", code);
    return p;
}

int echofi_air_turn_off(echofi_air_t *a)
{
    int p = echofi_air_read_power(a);
    if (p < 0) return -1;
    if (p == 0) return 0; /* already off: send nothing */
    /* the response may get lost and the unit may still say "On" right after: the reading decides */
    int sent = echofi_air_set_power(a, 0);
    const char *step = a->step;
    int code = a->code;
    for (int i = 0, mute = 0; i < ECHOFI_CONFIRM_TRIES && mute < 2; i++) { /* 2 failures: conversation lost */
        if (i && a->cfg->sleep_ms) a->cfg->sleep_ms(500u * (unsigned) i);
        p = echofi_air_read_power(a);
        if (p == 0) return 0;
        mute = p < 0 ? mute + 1 : 0;
    }
    if (sent != 0) {
        a->step = step;
        a->code = code;
    } /* the root cause is the command */
    else if (p == 1)
        log_(a, "ar continua ligado", 0);
    return -1;
}
