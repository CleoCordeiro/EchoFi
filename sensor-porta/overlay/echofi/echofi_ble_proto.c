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

size_t efb_json_escape(char *dst, size_t max, const char *src)
{
    size_t n = 0;
    if (max == 0) return 0;
    for (; *src && n + 7 < max; src++) {
        unsigned char c = (unsigned char) *src;
        if (c == '"' || c == '\\') {
            dst[n++] = '\\';
            dst[n++] = (char) c;
        } else if (c < 0x20) {
            n += (size_t) snprintf(dst + n, max - n, "\\u%04x", c);
        } else {
            dst[n++] = (char) c;
        }
    }
    dst[n] = 0;
    return n;
}

void efb_init(efb_t *p, const efb_host_t *h)
{
    memset(p, 0, sizeof *p);
    p->h = h;
    p->rx_n = 0xFFFF; /* espera um pedaço "primeiro" */
}

void efb_free(efb_t *p)
{
    free(p->file);
    p->file = NULL;
    p->file_total = p->file_got = 0;
}

/* ---- entrada ---- */
void efb_rx(efb_t *p, const uint8_t *data, size_t len)
{
    if (len < 1) return;
    uint8_t flags = data[0], seq = flags & 0x3F;
    int first = (flags & 0x80) != 0, last = (flags & 0x40) != 0;
    if (first) {
        if (p->ready) { /* ainda processando o quadro anterior */
            p->overrun = 1;
            p->rx_n = 0xFFFF; /* ignora o resto deste quadro */
            return;
        }
        p->rx_n = 0;
        p->rx_err = 0;
        p->rx_seq = seq;
    } else {
        if (p->rx_n == 0xFFFF || p->ready) return; /* quadro descartado */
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
        p->rx_n = 0xFFFF; /* só um "primeiro" recomeça */
        p->ready = 1;
    }
}

/* ---- saída ---- */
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

/* ---- comandos ---- */
static void op_hello(efb_t *p)
{
    char j[160], id[24];
    const char *i = p->h->id ? p->h->id(p->h->ctx) : "";
    efb_json_escape(id, sizeof id, i);
    snprintf(j, sizeof j, "{\"ok\":true,\"proto\":%d,\"id\":\"%s\",\"file_max\":%d,\"data_max\":%d,\"left\":%u}",
             EFB_PROTO_VERSION, id, EFB_FILE_MAX, EFB_FILE_DATA_MAX,
             p->h->seconds_left ? p->h->seconds_left(p->h->ctx) : 0u);
    reply_str(p, EFB_OP_HELLO, j);
}

static void op_wifi(efb_t *p, const uint8_t *d, size_t n)
{
    size_t sl = 0;
    while (sl < n && d[sl]) sl++;
    if (sl == 0 || sl > 32 || sl >= n) { reply_err(p, EFB_OP_WIFI, "bad_arg"); return; } /* precisa do '\0' */
    size_t pl = n - sl - 1;
    if (pl != 0 && (pl < 8 || pl > 63)) { reply_err(p, EFB_OP_WIFI, "bad_arg"); return; }
    char ssid[33], pass[64];
    memcpy(ssid, d, sl);
    ssid[sl] = 0;
    memcpy(pass, d + sl + 1, pl);
    pass[pl] = 0;
    if (memchr(pass, 0, pl)) { reply_err(p, EFB_OP_WIFI, "bad_arg"); return; }
    if (p->h->set_wifi(p->h->ctx, ssid, pass) != 0) reply_err(p, EFB_OP_WIFI, "fail");
    else reply_ok(p, EFB_OP_WIFI);
    memset(pass, 0, sizeof pass);
}

static void op_cfg(efb_t *p, const uint8_t *d, size_t n)
{
    char j[260];
    if (n == 0 || n >= sizeof j) { reply_err(p, EFB_OP_CFG, "bad_len"); return; }
    memcpy(j, d, n);
    j[n] = 0;
    if (p->h->set_cfg(p->h->ctx, j) != 0) reply_err(p, EFB_OP_CFG, "bad_arg");
    else reply_ok(p, EFB_OP_CFG);
}

static void op_file_begin(efb_t *p, const uint8_t *d, size_t n)
{
    efb_free(p);
    if (n != 7 || (d[0] != EFB_SLOT_PEM && d[0] != EFB_SLOT_KEY)) { reply_err(p, EFB_OP_FILE_BEGIN, "bad_arg"); return; }
    uint16_t total = rd16(d + 1);
    if (total == 0 || total > EFB_FILE_MAX) { reply_err(p, EFB_OP_FILE_BEGIN, "too_big"); return; }
    p->file = malloc(total);
    if (!p->file) { reply_err(p, EFB_OP_FILE_BEGIN, "no_mem"); return; }
    p->file_slot = d[0];
    p->file_total = total;
    p->file_got = 0;
    p->file_crc = (uint32_t) d[3] | ((uint32_t) d[4] << 8) | ((uint32_t) d[5] << 16) | ((uint32_t) d[6] << 24);
    reply_ok(p, EFB_OP_FILE_BEGIN);
}

static void op_file_data(efb_t *p, const uint8_t *d, size_t n)
{
    if (!p->file) { reply_err(p, EFB_OP_FILE_DATA, "state"); return; }
    if (n < 3 || n - 2 > EFB_FILE_DATA_MAX) { reply_err(p, EFB_OP_FILE_DATA, "bad_len"); return; }
    uint16_t off = rd16(d);
    size_t len = n - 2;
    if (off != p->file_got || (size_t) off + len > p->file_total) { reply_err(p, EFB_OP_FILE_DATA, "offset"); return; }
    memcpy(p->file + off, d + 2, len);
    p->file_got = (uint16_t) (off + len);
    reply_ok(p, EFB_OP_FILE_DATA);
}

static void op_file_end(efb_t *p)
{
    if (!p->file) { reply_err(p, EFB_OP_FILE_END, "state"); return; }
    if (p->file_got != p->file_total) { reply_err(p, EFB_OP_FILE_END, "short"); return; }
    if (efb_crc32(p->file, p->file_total) != p->file_crc) { efb_free(p); reply_err(p, EFB_OP_FILE_END, "crc"); return; }
    int r = p->h->put_file(p->h->ctx, p->file_slot, p->file, p->file_total);
    efb_free(p);
    if (r != 0) reply_err(p, EFB_OP_FILE_END, "fs");
    else reply_ok(p, EFB_OP_FILE_END);
}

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
    const uint8_t *d = p->rx + 1;
    size_t n = p->ready_n ? (size_t) p->ready_n - 1 : 0;
    int bad = p->rx_err || p->ready_n == 0;
    if (bad) {
        reply_err(p, op & 0x7F, "frame");
    } else {
        switch (op) {
        case EFB_OP_HELLO: op_hello(p); break;
        case EFB_OP_GET:
            if (p->h->get_state(p->h->ctx, p->tx, sizeof p->tx) < 0) reply_err(p, op, "too_big");
            else reply_str(p, op, p->tx);
            break;
        case EFB_OP_WIFI: op_wifi(p, d, n); break;
        case EFB_OP_CFG: op_cfg(p, d, n); break;
        case EFB_OP_FILE_BEGIN: op_file_begin(p, d, n); break;
        case EFB_OP_FILE_DATA: op_file_data(p, d, n); break;
        case EFB_OP_FILE_END: op_file_end(p); break;
        case EFB_OP_SCAN:
            if (p->h->scan(p->h->ctx, p->tx, sizeof p->tx) < 0) reply_err(p, op, "fail");
            else reply_str(p, op, p->tx);
            break;
        case EFB_OP_TEST: {
            int r = p->h->test(p->h->ctx);
            if (r == 0) reply_ok(p, op);
            else reply_err(p, op, r == 1 ? "busy" : "bad_state");
            break;
        }
        case EFB_OP_SAVE:
            reply_ok(p, op);
            p->h->save(p->h->ctx);
            break;
        case EFB_OP_EXIT:
            reply_ok(p, op);
            p->h->exit_(p->h->ctx);
            break;
        default: reply_err(p, 0x7F, "op"); break; /* resposta 0xFF */
        }
    }
    p->ready = 0;
    return 1;
}
