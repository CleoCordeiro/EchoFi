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

int echofi_oic_is_ac(const uint8_t *p, size_t n)
{
    static const char t[] = "\x74" ECHOFI_RT_AC; /* texto CBOR de 20 bytes */
    for (size_t i = 0; i + sizeof t - 1 <= n; i++)
        if (memcmp(p + i, t, sizeof t - 1) == 0) return 1;
    return 0;
}

size_t echofi_coap_build_post_power(uint8_t *buf, size_t max, uint16_t mid,
                                    const uint8_t token[ECHOFI_COAP_TOKEN_LEN], int on)
{
    static const char *const path[] = {"power", "vs", "0"};
    static const char key[] = "x.com.samsung.da.power";
    /* CBOR: mapa de 1 par {chave: "On"/"Off"} */
    uint8_t body[1 + 1 + 22 + 1 + 3];
    size_t bl = 0;
    body[bl++] = 0xa1;
    body[bl++] = (uint8_t) (0x60 | (sizeof key - 1));
    memcpy(body + bl, key, sizeof key - 1);
    bl += sizeof key - 1;
    if (on) { body[bl++] = 0x62; body[bl++] = 'O'; body[bl++] = 'n'; }
    else    { body[bl++] = 0x63; body[bl++] = 'O'; body[bl++] = 'f'; body[bl++] = 'f'; }

    size_t n = 0;
    if (max < 8 + 6 + 3 + 2 + 2 + 2 + 1 + bl) return 0;
    buf[n++] = 0x40 | ECHOFI_COAP_TOKEN_LEN;
    buf[n++] = 2; /* POST = 0.02 */
    buf[n++] = (uint8_t) (mid >> 8);
    buf[n++] = (uint8_t) (mid & 0xff);
    memcpy(buf + n, token, ECHOFI_COAP_TOKEN_LEN);
    n += ECHOFI_COAP_TOKEN_LEN;
    int last = 0;
    for (int i = 0; i < 3; i++) n += put_opt(buf + n, &last, 11, (const uint8_t *) path[i], strlen(path[i]));
    const uint8_t ct = ECHOFI_CBOR_CT;
    n += put_opt(buf + n, &last, 12, &ct, 1); /* Content-Format */
    n += put_opt(buf + n, &last, 17, &ct, 1); /* Accept */
    buf[n++] = 0xFF;
    memcpy(buf + n, body, bl);
    return n + bl;
}

size_t echofi_ocf_build_discovery(uint8_t *b, size_t max, uint16_t mid, const uint8_t token[8],
                                  const char *rt)
{
    size_t q = 3 + strlen(rt);
    if (q < 13 || q > 13 + 255 || max < 4 + 8 + 4 + 4 + 2 + q + 2) return 0;
    size_t n = 0;
    b[n++] = 0x58; /* ver 1, NON, TKL 8 */
    b[n++] = 0x01;
    b[n++] = (uint8_t) (mid >> 8);
    b[n++] = (uint8_t) (mid & 0xff);
    memcpy(b + n, token, 8); n += 8;
    b[n++] = 0xb3; memcpy(b + n, "oic", 3); n += 3;  /* Uri-Path oic */
    b[n++] = 0x03; memcpy(b + n, "res", 3); n += 3;  /* Uri-Path res */
    b[n++] = 0x4d; b[n++] = (uint8_t) (q - 13);      /* Uri-Query, tamanho estendido */
    memcpy(b + n, "rt=", 3); memcpy(b + n + 3, rt, q - 3); n += q;
    b[n++] = 0x21; b[n++] = 0x3c; /* Accept CBOR */
    return n;
}

int echofi_ocf_parse_discovery(const uint8_t *d, size_t n, char di[37], uint16_t *port)
{
    if (n < 6 || (d[0] >> 6) != 1) return -1;
    size_t i = 4 + (size_t) (d[0] & 0x0f);
    while (i < n && d[i] != 0xFF) { /* pula as options */
        int dl = d[i] >> 4, l = d[i] & 0x0f;
        i++;
        if (dl == 13) i++; else if (dl == 14) i += 2; else if (dl == 15) return -1;
        if (i > n) return -1;
        if (l == 13) { if (i >= n) return -1; l = d[i] + 13; i++; }
        else if (l == 14) { if (i + 1 >= n) return -1; l = ((d[i] << 8) | d[i + 1]) + 269; i += 2; }
        else if (l == 15) return -1;
        i += (size_t) l;
    }
    if (i >= n || d[i] != 0xFF) return -1;
    const uint8_t *p = d + i + 1;
    size_t pn = n - (i + 1);
    int have_di = 0, have_port = 0;
    for (size_t k = 0; k + 5 < pn; k++) {
        if (!have_di && p[k] == 0x62 && p[k + 1] == 'd' && p[k + 2] == 'i' && p[k + 3] == 0x78 &&
            p[k + 4] == 36 && k + 5 + 36 <= pn) {
            memcpy(di, p + k + 5, 36);
            di[36] = 0;
            have_di = 1;
        }
        if (!have_port && p[k] == 0x64 && memcmp(p + k + 1, "port", 4) == 0 && k + 7 < pn) {
            if (p[k + 5] == 0x19) { *port = (uint16_t) ((p[k + 6] << 8) | p[k + 7]); have_port = 1; }
            else if (p[k + 5] == 0x18) { *port = p[k + 6]; have_port = 1; }
        }
    }
    if (!have_port) *port = 0;
    return have_di ? 0 : -1;
}
