/* Configuration protocol over Bluetooth LE (documented in docs/ble-gatt.md). Portable and with no
 * I/O: it doesn't know the SDK BLE. The BLE side delivers incoming bytes with efb_rx() and a task
 * calls efb_poll(); responses go out through host->send(), one chunk (up to EFB_CHUNK bytes) at a
 * time.
 * Frame (message) = [op][payload...], up to EFB_FRAME_MAX bytes. Since a frame is larger than a BLE
 * packet, it travels in chunks of at most EFB_CHUNK bytes:
 *   chunk byte 0: bit 7 = first, bit 6 = last, bits 0-5 = chunk number (mod 64)
 *   following bytes: frame data
 * A "first" chunk always restarts the assembly (without losing sync). */
#ifndef ECHOFI_BLE_PROTO_H
#define ECHOFI_BLE_PROTO_H

#include "echofi_text.h"
#include <stddef.h>
#include <stdint.h>

#define EFB_PROTO_VERSION 1
#define EFB_CHUNK 20        /* maximum chunk size (default MTU 23 - 3) */
#define EFB_FRAME_MAX 640   /* op + payload */
#define EFB_FILE_MAX 3072   /* certificate or key */
#define EFB_FILE_DATA_MAX 400
#define EFB_DEFAULT_PASS "echofi" /* factory password; the app asks to change it (SETPASS) */
#define EFB_PASS_MIN 4
#define EFB_PASS_MAX 31
#define EFB_AUTH_TRIES 5          /* 5 wrong AUTHs end the session */

/* request: op; response: op | 0x80; unknown op: 0xFF */
enum {
    EFB_OP_HELLO = 0x01,      /* payload: client version (1 byte) */
    EFB_OP_GET = 0x02,        /* no payload */
    EFB_OP_WIFI = 0x03,       /* payload: ssid '\0' password */
    EFB_OP_CFG = 0x04,        /* payload: echofi_settings JSON (di, ip, port, wait_s, retry_s, max_tries) */
    EFB_OP_FILE_BEGIN = 0x05, /* payload: slot(1) total(u16) crc32(u32) */
    EFB_OP_FILE_DATA = 0x06,  /* payload: offset(u16) bytes... */
    EFB_OP_FILE_END = 0x07,   /* no payload */
    EFB_OP_SCAN = 0x08,       /* no payload: search for air conditioners on the network (takes ~10 s) */
    EFB_OP_TEST = 0x09,       /* no payload: air conditioner reading (read only); result in GET */
    EFB_OP_SAVE = 0x0A,       /* apply the stored Wi-Fi and restart */
    EFB_OP_EXIT = 0x0B,       /* end the session without applying the Wi-Fi */
    EFB_OP_AUTH = 0x0C,       /* payload: HMAC-SHA256(password, HELLO nonce), 32 bytes */
    EFB_OP_SETPASS = 0x0D,    /* payload: len(1) + new password (len bytes) XOR keystream; only after AUTH */
    EFB_OP_PINS = 0x0E, /* pin levels, to find the magnet's and the button's */
    EFB_OP_UNKNOWN = 0xFF
};
enum { EFB_SLOT_PEM = 1, EFB_SLOT_KEY = 2 };

typedef struct {
    void *ctx;
    const char *(*id)(void *ctx);                        /* name suffix, e.g. "AB12" */
    unsigned (*seconds_left)(void *ctx);                 /* time until Bluetooth shuts down */
    int (*get_state)(void *ctx, char *out, size_t max);  /* complete JSON object; -1 if it doesn't fit */
    int (*set_wifi)(void *ctx, const char *ssid, const char *pass); /* only stores; takes effect on SAVE */
    int (*set_cfg)(void *ctx, const char *json);         /* validates and writes; 0 = ok */
    int (*put_file)(void *ctx, int slot, const uint8_t *data, size_t len); /* writes to LittleFS; 0 = ok */
    int (*scan)(void *ctx, char *out, size_t max);       /* JSON object with the air conditioners found */
    int (*test)(void *ctx);                              /* starts the air conditioner reading; 0 = ok, 1 = busy */
    int (*save)(void *ctx);                              /* applies and restarts (after the response) */
    void (*exit_)(void *ctx);                            /* ends the session */
    int (*send)(void *ctx, const uint8_t *chunk, size_t len); /* 0 = sent; blocks until it fits */
    int (*get_pass)(void *ctx, char *out, size_t max);   /* stored password (text); 0 = none (the factory one applies) */
    int (*set_pass)(void *ctx, const char *pass);        /* stores the new password; 0 = ok */
    void (*random)(void *ctx, uint8_t *out, size_t n);   /* random bytes (nonces) */
    int (*pins)(void *ctx, int pull, char *out, size_t max); /* pin levels in JSON; pull: 1 = up, 2 = down */
} efb_host_t;

typedef struct {
    const efb_host_t *h;
    /* assembly of the incoming frame */
    uint8_t rx[EFB_FRAME_MAX];
    uint16_t rx_n;
    uint8_t rx_seq;
    volatile uint8_t ready;  /* 1 = a complete frame is waiting for efb_poll() */
    uint8_t rx_err;          /* 1 = lost chunk or frame too large */
    uint8_t overrun;         /* a frame arrived while another was still waiting */
    uint16_t ready_n;
    /* file upload in progress */
    uint8_t *file;
    uint16_t file_total, file_got;
    uint8_t file_slot;
    uint32_t file_crc;
    uint8_t tx_seq;
    /* authentication */
    char pass[EFB_PASS_MAX + 1];
    uint8_t pass_default;   /* 1 = still the factory password */
    uint8_t pass_loaded;
    uint8_t nonce[8];       /* from the last HELLO; good for one AUTH */
    uint8_t nonce_ok;
    uint8_t n2[8];          /* good for one SETPASS */
    uint8_t authed;
    uint8_t fails;
    char tx[EFB_FRAME_MAX + 8];
} efb_t;

void efb_init(efb_t *p, const efb_host_t *h);
void efb_free(efb_t *p); /* releases the file buffer, if any */

/* Receives a chunk (one BLE packet). May run in the BLE task: it only copies. */
void efb_rx(efb_t *p, const uint8_t *data, size_t len);

/* Processes the complete frame, if any, and responds. Returns 1 if it processed something. */
int efb_poll(efb_t *p);

/* Writes the response (op|0x80 + JSON) in chunks through host->send. */
int efb_send_frame(efb_t *p, uint8_t op, const char *payload, size_t n);

/* SHA-256 and HMAC-SHA256 (portable, no mbedTLS) */
void efb_sha256(const uint8_t *d, size_t n, uint8_t out[32]);
void efb_hmac_sha256(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[32]);

uint32_t efb_crc32(const uint8_t *d, size_t n); /* same CRC32 as zlib */


#endif
