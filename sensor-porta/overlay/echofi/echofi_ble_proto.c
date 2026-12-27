#include "echofi_ble_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t efb_crc32(const uint8_t *d, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/* ---- SHA-256 / HMAC ---- */
static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

typedef struct {
    uint32_t h[8];
    uint8_t buf[64];
    size_t n;
    uint64_t total;
} sha_t;

static void sha_block(sha_t *s, const uint8_t *b)
{
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t) b[4 * i] << 24) | ((uint32_t) b[4 * i + 1] << 16) | ((uint32_t) b[4 * i + 2] << 8) |
               b[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(v, s->h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR(v[4], 6) ^ ROR(v[4], 11) ^ ROR(v[4], 25), ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t t1 = v[7] + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ROR(v[0], 2) ^ ROR(v[0], 13) ^ ROR(v[0], 22), mj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        uint32_t t2 = S0 + mj;
        v[7] = v[6];
        v[6] = v[5];
        v[5] = v[4];
        v[4] = v[3] + t1;
        v[3] = v[2];
        v[2] = v[1];
        v[1] = v[0];
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) s->h[i] += v[i];
}

static void sha_init(sha_t *s)
{
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
    s->n = 0;
    s->total = 0;
}

static void sha_update(sha_t *s, const uint8_t *d, size_t n)
{
    s->total += n;
    while (n) {
        size_t t = 64 - s->n < n ? 64 - s->n : n;
        memcpy(s->buf + s->n, d, t);
        s->n += t;
        d += t;
        n -= t;
        if (s->n == 64) {
            sha_block(s, s->buf);
            s->n = 0;
        }
    }
}

static void sha_final(sha_t *s, uint8_t out[32])
{
    uint64_t bits = s->total * 8;
    uint8_t pad = 0x80;
    sha_update(s, &pad, 1);
    pad = 0;
    while (s->n != 56) sha_update(s, &pad, 1);
    uint8_t l[8];
    for (int i = 0; i < 8; i++) l[i] = (uint8_t) (bits >> (56 - 8 * i));
    sha_update(s, l, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t) (s->h[i] >> 24);
        out[4 * i + 1] = (uint8_t) (s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t) (s->h[i] >> 8);
        out[4 * i + 3] = (uint8_t) s->h[i];
    }
}

void efb_sha256(const uint8_t *d, size_t n, uint8_t out[32])
{
    sha_t s;
    sha_init(&s);
    sha_update(&s, d, n);
    sha_final(&s, out);
}

void efb_hmac_sha256(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[32])
{
    uint8_t k[64] = {0}, ip[64], op[64], in[32];
    if (klen > 64) efb_sha256(key, klen, k);
    else memcpy(k, key, klen);
    for (int i = 0; i < 64; i++) {
        ip[i] = k[i] ^ 0x36;
        op[i] = k[i] ^ 0x5c;
    }
    sha_t s;
    sha_init(&s);
    sha_update(&s, ip, 64);
    sha_update(&s, msg, mlen);
    sha_final(&s, in);
    sha_init(&s);
    sha_update(&s, op, 64);
    sha_update(&s, in, 32);
    sha_final(&s, out);
}

void efb_init(efb_t *p, const efb_host_t *h)
{
    memset(p, 0, sizeof *p);
    p->h = h;
    p->rx_n = 0xFFFF; /* expects a "first" chunk */
}

void efb_free(efb_t *p)
{
    free(p->file);
    p->file = NULL;
    p->file_total = p->file_got = 0;
}

/* ---- input ---- */
void efb_rx(efb_t *p, const uint8_t *data, size_t len)
{
    if (len < 1) return;
    uint8_t flags = data[0], seq = flags & 0x3F;
    int first = (flags & 0x80) != 0, last = (flags & 0x40) != 0;
    if (first) {
        if (p->ready) { /* still processing the previous frame */
            p->overrun = 1;
            p->rx_n = 0xFFFF; /* ignore the rest of this frame */
            return;
        }
        p->rx_n = 0;
        p->rx_err = 0;
        p->rx_seq = seq;
    } else {
        if (p->rx_n == 0xFFFF || p->ready) return; /* frame dropped */
        if (seq != (uint8_t) ((p->rx_seq + 1) & 0x3F)) p->rx_err = 1;
        p->rx_seq = seq;
    }
    if (p->rx_n == 0xFFFF) return;
    if (p->rx_n + (len - 1) > EFB_FRAME_MAX) {
        p->rx_err = 1;
    } else {
        memcpy(p->rx + p->rx_n, data + 1, len - 1);
        p->rx_n = (uint16_t) (p->rx_n + len - 1);
    }
    if (last) {
        p->ready_n = p->rx_n;
        p->rx_n = 0xFFFF; /* only a "first" starts over */
        p->ready = 1;
    }
}

/* ---- output ---- */
int efb_send_frame(efb_t *p, uint8_t op, const char *payload, size_t n)
{
    uint8_t chunk[EFB_CHUNK];
    size_t total = n + 1, off = 0;
    int first = 1;
    while (off < total) {
        size_t room = EFB_CHUNK - 1, take = total - off < room ? total - off : room;
        for (size_t i = 0; i < take; i++) {
            size_t k = off + i;
            chunk[1 + i] = k == 0 ? op : (uint8_t) payload[k - 1];
        }
        off += take;
        chunk[0] = (uint8_t) ((first ? 0x80 : 0) | (off >= total ? 0x40 : 0) | (p->tx_seq & 0x3F));
        p->tx_seq = (uint8_t) ((p->tx_seq + 1) & 0x3F);
        first = 0;
        if (p->h->send(p->h->ctx, chunk, take + 1) != 0) return -1;
    }
    return 0;
}

static int reply_str(efb_t *p, uint8_t op, const char *json)
{
    return efb_send_frame(p, (uint8_t) (op | 0x80), json, strlen(json));
}

static int reply_ok(efb_t *p, uint8_t op) { return reply_str(p, op, "{\"ok\":true}"); }

static int reply_err(efb_t *p, uint8_t op, const char *code)
{
    char j[48];
    snprintf(j, sizeof j, "{\"ok\":false,\"err\":\"%s\"}", code);
    return reply_str(p, op, j);
}

static uint16_t rd16(const uint8_t *b) { return (uint16_t) (b[0] | (b[1] << 8)); }

/* ---- password authentication (challenge and response; the password is never sent) ---- */
static void hex(char *dst, const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) sprintf(dst + 2 * i, "%02x", b[i]);
}

static void load_pass(efb_t *p)
{
    if (p->pass_loaded) return;
    p->pass_loaded = 1;
    int n = p->h->get_pass ? p->h->get_pass(p->h->ctx, p->pass, sizeof p->pass) : 0;
    if (n < EFB_PASS_MIN || n > EFB_PASS_MAX) {
        snprintf(p->pass, sizeof p->pass, "%s", EFB_DEFAULT_PASS);
        p->pass_default = 1;
    } else {
        p->pass[n] = 0;
        p->pass_default = 0;
    }
}

static void new_nonce(efb_t *p, uint8_t *n8) { p->h->random(p->h->ctx, n8, 8); }

static void op_auth(efb_t *p, const uint8_t *d, size_t n)
{
    load_pass(p);
    uint8_t want[32];
    if (!p->nonce_ok || n != 32) {
        reply_err(p, EFB_OP_AUTH, "bad_arg");
        return;
    }
    efb_hmac_sha256((const uint8_t *) p->pass, strlen(p->pass), p->nonce, 8, want);
    p->nonce_ok = 0; /* each nonce is good for one attempt */
    uint8_t diff = 0;
    for (int i = 0; i < 32; i++) diff |= (uint8_t) (want[i] ^ d[i]);
    if (diff) {
        char j[64];
        p->fails++;
        snprintf(j, sizeof j, "{\"ok\":false,\"err\":\"auth\",\"left\":%d}", EFB_AUTH_TRIES - p->fails);
        reply_str(p, EFB_OP_AUTH, j);
        if (p->fails >= EFB_AUTH_TRIES) p->h->exit_(p->h->ctx); /* locks the session */
        return;
    }
    p->authed = 1;
    p->fails = 0;
    new_nonce(p, p->n2);
    char j[64], h[17];
    hex(h, p->n2, 8);
    snprintf(j, sizeof j, "{\"ok\":true,\"n2\":\"%s\",\"default\":%s}", h, p->pass_default ? "true" : "false");
    reply_str(p, EFB_OP_AUTH, j);
}

/* new password = bytes XOR HMAC(current password, n2 || "pw"): whoever sniffs the radio can't read the new password */
static void op_setpass(efb_t *p, const uint8_t *d, size_t n)
{
    if (n < 1 || (size_t) d[0] + 1 != n || d[0] < EFB_PASS_MIN || d[0] > EFB_PASS_MAX) {
        reply_err(p, EFB_OP_SETPASS, "bad_arg");
        return;
    }
    uint8_t msg[10], ks[32];
    memcpy(msg, p->n2, 8);
    msg[8] = 'p';
    msg[9] = 'w';
    efb_hmac_sha256((const uint8_t *) p->pass, strlen(p->pass), msg, 10, ks);
    char np[EFB_PASS_MAX + 1];
    for (int i = 0; i < d[0]; i++) {
        np[i] = (char) (d[1 + i] ^ ks[i]);
        if ((unsigned char) np[i] < 0x20 || (unsigned char) np[i] > 0x7E) {
            reply_err(p, EFB_OP_SETPASS, "bad_arg");
            return;
        }
    }
    np[d[0]] = 0;
    if (p->h->set_pass(p->h->ctx, np) != 0) {
        reply_err(p, EFB_OP_SETPASS, "fs");
        return;
    }
    memcpy(p->pass, np, sizeof np);
    p->pass_default = 0;
    new_nonce(p, p->n2); /* the keystream does not repeat */
    char j[48], h[17];
    hex(h, p->n2, 8);
    snprintf(j, sizeof j, "{\"ok\":true,\"n2\":\"%s\"}", h);
    reply_str(p, EFB_OP_SETPASS, j);
    memset(np, 0, sizeof np);
}

/* ---- commands ---- */
static void op_hello(efb_t *p)
{
    char j[200], id[24], nh[17];
    load_pass(p);
    new_nonce(p, p->nonce);
    p->nonce_ok = 1;
    hex(nh, p->nonce, 8);
    const char *i = p->h->id ? p->h->id(p->h->ctx) : "";
    efb_json_escape(id, sizeof id, i);
    snprintf(j, sizeof j,
             "{\"ok\":true,\"proto\":%d,\"id\":\"%s\",\"nonce\":\"%s\",\"authed\":%s,\"file_max\":%d,\"data_max\":%d,"
             "\"left\":%u}",
             EFB_PROTO_VERSION, id, nh, p->authed ? "true" : "false", EFB_FILE_MAX, EFB_FILE_DATA_MAX,
             p->h->seconds_left ? p->h->seconds_left(p->h->ctx) : 0u);
    reply_str(p, EFB_OP_HELLO, j);
}

static void op_wifi(efb_t *p, const uint8_t *d, size_t n)
{
    size_t sl = 0;
    while (sl < n && d[sl]) sl++;
    if (sl == 0 || sl > 32 || sl >= n) {
        reply_err(p, EFB_OP_WIFI, "bad_arg");
        return;
    } /* needs the '\0' */
    size_t pl = n - sl - 1;
    if (pl != 0 && (pl < 8 || pl > 63)) {
        reply_err(p, EFB_OP_WIFI, "bad_arg");
        return;
    }
    char ssid[33], pass[64];
    memcpy(ssid, d, sl);
    ssid[sl] = 0;
    memcpy(pass, d + sl + 1, pl);
    pass[pl] = 0;
    if (memchr(pass, 0, pl)) {
        reply_err(p, EFB_OP_WIFI, "bad_arg");
        return;
    }
    if (p->h->set_wifi(p->h->ctx, ssid, pass) != 0) reply_err(p, EFB_OP_WIFI, "fail");
    else reply_ok(p, EFB_OP_WIFI);
    memset(pass, 0, sizeof pass);
}

static void op_cfg(efb_t *p, const uint8_t *d, size_t n)
{
    char j[260];
    if (n == 0 || n >= sizeof j) {
        reply_err(p, EFB_OP_CFG, "bad_len");
        return;
    }
    memcpy(j, d, n);
    j[n] = 0;
    if (p->h->set_cfg(p->h->ctx, j) != 0) reply_err(p, EFB_OP_CFG, "bad_arg");
    else reply_ok(p, EFB_OP_CFG);
}

static void op_file_begin(efb_t *p, const uint8_t *d, size_t n)
{
    efb_free(p);
    if (n != 7 || (d[0] != EFB_SLOT_PEM && d[0] != EFB_SLOT_KEY)) {
        reply_err(p, EFB_OP_FILE_BEGIN, "bad_arg");
        return;
    }
    uint16_t total = rd16(d + 1);
    if (total == 0 || total > EFB_FILE_MAX) {
        reply_err(p, EFB_OP_FILE_BEGIN, "too_big");
        return;
    }
    p->file = malloc(total);
    if (!p->file) {
        reply_err(p, EFB_OP_FILE_BEGIN, "no_mem");
        return;
    }
    p->file_slot = d[0];
    p->file_total = total;
    p->file_got = 0;
    p->file_crc = (uint32_t) d[3] | ((uint32_t) d[4] << 8) | ((uint32_t) d[5] << 16) | ((uint32_t) d[6] << 24);
    reply_ok(p, EFB_OP_FILE_BEGIN);
}

static void op_file_data(efb_t *p, const uint8_t *d, size_t n)
{
    if (!p->file) {
        reply_err(p, EFB_OP_FILE_DATA, "state");
        return;
    }
    if (n < 3 || n - 2 > EFB_FILE_DATA_MAX) {
        reply_err(p, EFB_OP_FILE_DATA, "bad_len");
        return;
    }
    uint16_t off = rd16(d);
    size_t len = n - 2;
    if (off != p->file_got || (size_t) off + len > p->file_total) {
        reply_err(p, EFB_OP_FILE_DATA, "offset");
        return;
    }
    memcpy(p->file + off, d + 2, len);
    p->file_got = (uint16_t) (off + len);
    reply_ok(p, EFB_OP_FILE_DATA);
}

static void op_file_end(efb_t *p)
{
    if (!p->file) {
        reply_err(p, EFB_OP_FILE_END, "state");
        return;
    }
    if (p->file_got != p->file_total) {
        reply_err(p, EFB_OP_FILE_END, "short");
        return;
    }
    if (efb_crc32(p->file, p->file_total) != p->file_crc) {
        efb_free(p);
        reply_err(p, EFB_OP_FILE_END, "crc");
        return;
    }
    int r = p->h->put_file(p->h->ctx, p->file_slot, p->file, p->file_total);
    efb_free(p);
    if (r != 0) reply_err(p, EFB_OP_FILE_END, "fs");
    else reply_ok(p, EFB_OP_FILE_END);
}

static void op_get(efb_t *p)
{
    if (p->h->get_state(p->h->ctx, p->tx, sizeof p->tx) < 0) reply_err(p, EFB_OP_GET, "too_big");
    else reply_str(p, EFB_OP_GET, p->tx);
}

static void op_scan(efb_t *p)
{
    if (p->h->scan(p->h->ctx, p->tx, sizeof p->tx) < 0) reply_err(p, EFB_OP_SCAN, "fail");
    else reply_str(p, EFB_OP_SCAN, p->tx);
}

static void op_pins(efb_t *p, const uint8_t *d, size_t n) /* [pull], optional */
{
    if (n > 1 || (n == 1 && d[0] != 1 && d[0] != 2)) reply_err(p, EFB_OP_PINS, "bad_arg");
    else if (p->h->pins(p->h->ctx, n ? d[0] : 1, p->tx, sizeof p->tx) < 0) reply_err(p, EFB_OP_PINS, "fail");
    else reply_str(p, EFB_OP_PINS, p->tx);
}

static void op_test(efb_t *p)
{
    int r = p->h->test(p->h->ctx);
    if (r == 0) reply_ok(p, EFB_OP_TEST);
    else reply_err(p, EFB_OP_TEST, r == 1 ? "busy" : "bad_state");
}

static void dispatch(efb_t *p, uint8_t op, const uint8_t *d, size_t n)
{
    switch (op) {
    case EFB_OP_HELLO: op_hello(p); break;
    case EFB_OP_AUTH: op_auth(p, d, n); break;
    case EFB_OP_SETPASS: op_setpass(p, d, n); break;
    case EFB_OP_GET: op_get(p); break;
    case EFB_OP_WIFI: op_wifi(p, d, n); break;
    case EFB_OP_CFG: op_cfg(p, d, n); break;
    case EFB_OP_FILE_BEGIN: op_file_begin(p, d, n); break;
    case EFB_OP_FILE_DATA: op_file_data(p, d, n); break;
    case EFB_OP_FILE_END: op_file_end(p); break;
    case EFB_OP_SCAN: op_scan(p); break;
    case EFB_OP_PINS: op_pins(p, d, n); break;
    case EFB_OP_TEST: op_test(p); break;
    case EFB_OP_SAVE:
        reply_ok(p, op);
        p->h->save(p->h->ctx);
        break;
    case EFB_OP_EXIT:
        reply_ok(p, op);
        p->h->exit_(p->h->ctx);
        break;
    default: reply_err(p, 0x7F, "op"); break; /* response 0xFF */
    }
}

/* What may be asked before the password. */
static int open_to_all(uint8_t op) { return op == EFB_OP_HELLO || op == EFB_OP_AUTH || op == EFB_OP_EXIT; }

int efb_poll(efb_t *p)
{
    if (!p->ready) {
        if (p->overrun) {
            p->overrun = 0;
            reply_err(p, 0x7F, "busy");
            return 1;
        }
        return 0;
    }
    uint8_t op = p->ready_n ? p->rx[0] : 0;
    if (p->rx_err || p->ready_n == 0) reply_err(p, op & 0x7F, "frame");
    else if (!open_to_all(op) && !p->authed) reply_err(p, op, "auth");
    else dispatch(p, op, p->rx + 1, (size_t) p->ready_n - 1);
    p->ready = 0;
    return 1;
}
