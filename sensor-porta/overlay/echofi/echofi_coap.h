/* Minimal CoAP/CBOR to talk to the Samsung air conditioner (OCF). No I/O and no dependencies beyond
 * libc: the same file builds in the firmware (BK7231N) and in the PC test. Ported from
 * air_control.c (branch esp32-legado). */
#ifndef ECHOFI_COAP_H
#define ECHOFI_COAP_H

#include <stddef.h>
#include <stdint.h>

#define ECHOFI_COAP_TOKEN_LEN 4
#define ECHOFI_COAP_PORT 5683    /* no security: discovery and /oic/d */
#define ECHOFI_DTLS_PORT 49154   /* usual secure port of the air conditioner */
#define ECHOFI_CBOR_CT 60 /* application/cbor */

/* Builds a confirmable GET (CON) of the given path (separate segments), Accept CBOR. Returns the
 * size written, or 0 if it doesn't fit in max. */
size_t echofi_coap_build_get(uint8_t *buf, size_t max, uint16_t mid,
                             const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                             const char *const *path, int nseg);

typedef enum {
    ECHOFI_RSP_BAD = -1,     /* invalid datagram or from another request */
    ECHOFI_RSP_EMPTY_ACK = 0,/* empty ACK: the response comes separately */
    ECHOFI_RSP_DATA = 1      /* response with the right token */
} echofi_rsp_kind_t;

typedef struct {
    int code;                /* 2.05 -> 205 */
    int needs_ack;           /* CON response: reply with ACK */
    uint16_t mid;
    const uint8_t *payload;  /* points inside the datagram */
    size_t payload_len;
} echofi_rsp_t;

/* Interprets a received datagram. mid/token are those of the request sent. */
echofi_rsp_kind_t echofi_coap_parse(const uint8_t *d, size_t n, uint16_t req_mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                                    echofi_rsp_t *out);

/* Empty ACK (4 bytes) for a CON response. */
void echofi_coap_build_ack(uint8_t out[4], uint16_t mid);

/* CBOR from the air conditioner: the map has indefinite length, so we just look for the key in the
 * byte stream and read the text that follows. */
int echofi_cbor_find_text(const uint8_t *p, size_t n, const char *key,
                          char *out, size_t out_max);

/* "x.com.samsung.da.power": 1 = On, 0 = Off, -1 = not found. */
int echofi_parse_power(const uint8_t *p, size_t n);


/* POST /power/vs/0 with CBOR {"x.com.samsung.da.power": "On"|"Off"}. CON, 4-byte token,
 * Content-Format and Accept CBOR. 0 if it doesn't fit. */
size_t echofi_coap_build_post_power(uint8_t *buf, size_t max, uint16_t mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN], int on);

/* OCF discovery: GET /oic/res?rt=<rt>, NON, 8-byte token. 0 if it doesn't fit. RT_AC: only an air
 * conditioner answers, but without the port. RT_DOXM: any device, with the port. */
#define ECHOFI_RT_AC "oic.d.airconditioner"
#define ECHOFI_RT_DOXM "oic.r.doxm"
size_t echofi_ocf_build_discovery(uint8_t *buf, size_t max, uint16_t mid, const uint8_t token[8],
                                  const char *rt);

/* Discovery response (any token): extracts di and secure port (0 = came without a port). 0 = ok, -1
 * = not a device response. */
int echofi_ocf_parse_discovery(const uint8_t *d, size_t n, char di[37], uint16_t *port);

/* 1 if the CBOR response of GET /oic/d declares the type "oic.d.airconditioner". */
int echofi_oic_is_ac(const uint8_t *payload, size_t n);

#endif
