/* CoAP client over DTLS 1.2 for the Samsung WindFree air conditioner (port 49154),
 * ECDHE-ECDSA-AES128-GCM-SHA256, self-signed client certificate. Reads /oic/d (di, name) and
 * /power/vs/0 (on/off) and turns it off with a POST.
 * The I/O (UDP socket, clock) is injected by the caller: the firmware passes lwip, the PC test
 * passes POSIX/Winsock sockets. mbedTLS 2.28.x. */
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
    void *io_ctx;                         /* passed to the functions below */
    mbedtls_ssl_send_t *io_send;
    mbedtls_ssl_recv_t *io_recv;
    mbedtls_ssl_recv_timeout_t *io_recv_timeout;
    uint32_t (*millis)(void);             /* monotonic clock in ms */
    const char *cert_pem;                 /* client certificate (PEM) */
    const char *key_pem;                  /* private key (PEM) */
    void (*log)(const char *msg, int code); /* optional */
    void (*sleep_ms)(uint32_t ms);       /* optional: wait between confirmations */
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
    const char *step; /* last step that failed (fixed text), NULL = none */
    int code;         /* its code: mbedTLS code (<0), CoAP code (>0) or 0 */
    int sent;         /* 1 = a command was sent in this conversation */
} echofi_air_t;

/* Does the handshake. 0 = ok, <0 = mbedTLS code (or -1 for misuse). */
int echofi_air_open(echofi_air_t *a, const echofi_air_cfg_t *cfg);
void echofi_air_close(echofi_air_t *a);

/* GET of a path; the CBOR payload goes to out. Returns the payload size (>= 0) or < 0 on error;
 * *code = CoAP code (205 = 2.05). */
int echofi_air_get(echofi_air_t *a, const char *const *path, int nseg,
                   uint8_t *out, size_t out_max, int *code);

/* GET /oic/d: copies di and name (if found). 0 = ok. */
int echofi_air_read_info(echofi_air_t *a, char di[37], char *name, size_t name_max);

/* GET /power/vs/0: 1 = on, 0 = off, <0 = error. */
int echofi_air_read_power(echofi_air_t *a);

/* WARNING: sends a command to the air conditioner. POST /power/vs/0 (only once, never repeats). 0 =
 * ok. The firmware only gets here through echofi_air_turn_off, when the door rule says so; the PC
 * test only uses it against the fake air conditioner on 127.0.0.1. */
int echofi_air_set_power(echofi_air_t *a, int on);

/* Reads the state; if on, turns it off (a single POST) and confirms up to ECHOFI_CONFIRM_TRIES
 * times, even if the POST response gets lost. 0 = the reading confirmed it is off, <0 = not
 * confirmed (see step and code). Sends nothing if the air conditioner is already off. */
#define ECHOFI_CONFIRM_TRIES 5
int echofi_air_turn_off(echofi_air_t *a);

#endif
