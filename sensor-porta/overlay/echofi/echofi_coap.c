#include "echofi_coap.h"

#include <string.h>

static size_t put_opt(uint8_t *p, int *last, int num, const uint8_t *val, size_t len)
{
    /* delta e tamanho cabem em um nibble neste uso (< 13). */
    p[0] = (uint8_t) (((num - *last) << 4) | len);
    memcpy(p + 1, val, len);
    *last = num;
    return 1 + len;
}

size_t echofi_coap_build_get(uint8_t *buf, size_t max, uint16_t mid,
                             const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                             const char *const *path, int nseg)
{
    size_t need = 8 + 2; /* cabeçalho + token + opção Accept */
    for (int i = 0; i < nseg; i++) {
        size_t l = strlen(path[i]);
        if (l >= 13) return 0;
        need += 1 + l;
    }
    if (need > max) return 0;

    size_t n = 0;
    buf[n++] = 0x40 | ECHOFI_COAP_TOKEN_LEN; /* ver 1, CON, TKL 4 */
    buf[n++] = 1;                            /* GET = 0.01 */
    buf[n++] = (uint8_t) (mid >> 8);
    buf[n++] = (uint8_t) (mid & 0xff);
    memcpy(buf + n, token, ECHOFI_COAP_TOKEN_LEN);
    n += ECHOFI_COAP_TOKEN_LEN;
    int last = 0;
    for (int i = 0; i < nseg; i++) {
        n += put_opt(buf + n, &last, 11, (const uint8_t *) path[i], strlen(path[i]));
    }
    const uint8_t ct = ECHOFI_CBOR_CT;
    n += put_opt(buf + n, &last, 17, &ct, 1); /* Accept */
    return n;
}

echofi_rsp_kind_t echofi_coap_parse(const uint8_t *d, size_t n, uint16_t req_mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN],
                                    echofi_rsp_t *out)
{
    if (n < 4 || (d[0] >> 6) != 1) return ECHOFI_RSP_BAD;
    int type = (d[0] >> 4) & 3, tkl = d[0] & 0x0f, cls = d[1];
    uint16_t rmid = (uint16_t) ((d[2] << 8) | d[3]);

    if (cls == 0) { /* vazio: ACK da nossa CON, ou ping */
        return (type == 2 && rmid == req_mid) ? ECHOFI_RSP_EMPTY_ACK : ECHOFI_RSP_BAD;
    }
    if (tkl != ECHOFI_COAP_TOKEN_LEN || n < 4u + tkl ||
        memcmp(d + 4, token, ECHOFI_COAP_TOKEN_LEN) != 0)
        return ECHOFI_RSP_BAD; /* de outro pedido */

    size_t i = 4 + (size_t) tkl;
    while (i < n && d[i] != 0xFF) { /* pula as options até o marcador */
        int dl = d[i] >> 4, l = d[i] & 0x0f;
        i++;
        if (dl == 13) i++; else if (dl == 14) i += 2; else if (dl == 15) return ECHOFI_RSP_BAD;
        if (i > n) return ECHOFI_RSP_BAD;
        if (l == 13) { if (i >= n) return ECHOFI_RSP_BAD; l = d[i] + 13; i++; }
        else if (l == 14) { if (i + 1 >= n) return ECHOFI_RSP_BAD; l = ((d[i] << 8) | d[i + 1]) + 269; i += 2; }
        else if (l == 15) return ECHOFI_RSP_BAD;
        i += (size_t) l;
    }
    if (i > n) return ECHOFI_RSP_BAD;

    out->code = (cls >> 5) * 100 + (cls & 0x1f);
    out->needs_ack = (type == 0);
    out->mid = rmid;
    if (i < n && d[i] == 0xFF) {
        out->payload = d + i + 1;
        out->payload_len = n - (i + 1);
    } else {
        out->payload = NULL;
        out->payload_len = 0;
    }
    return ECHOFI_RSP_DATA;
}

void echofi_coap_build_ack(uint8_t out[4], uint16_t mid)
{
    out[0] = 0x60; /* ver 1, ACK, TKL 0 */
    out[1] = 0;
    out[2] = (uint8_t) (mid >> 8);
    out[3] = (uint8_t) (mid & 0xff);
}

int echofi_cbor_find_text(const uint8_t *p, size_t n, const char *key,
                          char *out, size_t out_max)
{
    size_t klen = strlen(key);
    if (klen > 23 || out_max == 0) return -1; /* chave curta: 1 byte de cabeçalho */
    for (size_t i = 0; i + 1 + klen + 1 < n; i++) {
        if (p[i] != (0x60 | klen) || memcmp(p + i + 1, key, klen) != 0) continue;
        const uint8_t *v = p + i + 1 + klen;
        size_t left = n - (i + 1 + klen), vl, hdr;
        if ((v[0] & 0xe0) != 0x60) continue; /* o valor não é texto */
        if ((v[0] & 0x1f) < 24) { vl = v[0] & 0x1f; hdr = 1; }
        else if ((v[0] & 0x1f) == 24 && left >= 2) { vl = v[1]; hdr = 2; }
        else continue;
        if (hdr + vl > left || vl + 1 > out_max) continue;
        memcpy(out, v + hdr, vl);
        out[vl] = 0;
        return (int) vl;
    }
    return -1;
}

int echofi_parse_power(const uint8_t *p, size_t n)
{
    char v[8];
    if (echofi_cbor_find_text(p, n, "x.com.samsung.da.power", v, sizeof v) < 0) return -1;
    if (strcmp(v, "On") == 0) return 1;
    if (strcmp(v, "Off") == 0) return 0;
    return -1;
}
