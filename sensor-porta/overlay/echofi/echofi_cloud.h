/* Sends the sensor state to Firebase (format in docs/firebase.md). Portable: the network comes in
 * through functions (tested on the PC in host/test_cloud.c). The HTTPS connection is reused between
 * requests to the same host. */
#ifndef ECHOFI_CLOUD_H
#define ECHOFI_CLOUD_H
#include <stddef.h>
#include <stdint.h>

#include "echofi_json.h"

#include "mbedtls/ssl.h"

#define ECHOFI_UID_MAX 129
#define ECHOFI_REFRESH_MAX 512
#define ECHOFI_TOKEN_MAX 1600

/* Identity of the sensor in Firebase Auth (its own anonymous account). The driver keeps it in flash. */
typedef struct {
    char uid[ECHOFI_UID_MAX];
    char refresh[ECHOFI_REFRESH_MAX];
    char id_token[ECHOFI_TOKEN_MAX]; /* valid for 1 h; the sensor has no clock, so it tries and renews on 401 */
} echofi_auth_t;

typedef struct {
    const char *owner; /* uid of the app account that may read */
    const char *ip; /* NULL or "" = don't send */
    int door; /* 1 open, 0 closed, -1 don't send */
    int door_changed; /* 1 = update door_at */
    int battery_mv; /* <0 = don't send */
    int battery_pct;
    int air; /* 0 nothing, 1 turned off, 2 failed */
    unsigned wakes; /* wake-ups since the record exists (0 = don't send the three) */
    unsigned awake_s; /* seconds awake in the previous cycle */
    int reason; /* reason for this wake-up: 0 power-on, 1 restart, 3 pin, 4 timer */
    uint32_t applied; /* version of the applied settings, still to be confirmed in the database (0 = nothing) */
    unsigned fw; /* running firmware version (0 = don't send) */
    uint32_t fw_req; /* update request being handled (0 = none): sends the next two too */
    const char *fw_state; /* "downloading", "waiting", "battery", "failed" or "" */
    const char *fw_err; /* why it failed, or "" */
    int fetch_only; /* 1 = only read the settings (before turning the air off); the fields above are not sent */
} echofi_event_t;

typedef struct {
    void *ctx;
    int (*open)(void *ctx, const char *host); /* DNS + TCP on port 443; 0 = ok */
    void (*close)(void *ctx);
    mbedtls_ssl_send_t *send; /* receive ctx */
    mbedtls_ssl_recv_timeout_t *recv;
    uint32_t (*millis)(void);
    int (*stop)(void *ctx); /* 1 = give up now (the air conditioner has priority) */
} echofi_net_t;

/* PATCH JSON. Returns the size or -1. */
int echofi_cloud_body(char *out, size_t max, const echofi_event_t *e);

#define ECHOFI_REMOTE_MAX 384

typedef struct {
    int auth_changed; /* 1 = `a` changed (store it, even if the upload fails) */
    int reported; /* 1 = `applied` was written */
    char remote[ECHOFI_REMOTE_MAX]; /* settings/<id> as received; "" = no response or no settings */
} echofi_cloud_res_t;

/* settings "version": 1 to 4294967295; 0 = absent or invalid. */
uint32_t echofi_version_from_json(const char *json);

/* "owner" in a configuration JSON: 1 = present and valid (may be ""), 0 = absent, -1 = invalid. */
int echofi_owner_from_json(const char *json, char out[ECHOFI_UID_MAX]);

/* Creates the account or renews the token if needed, sends the event and, on the same connection,
 * confirms `applied` and reads the settings. 0 = event written (the two extras may fail: see res).
 * With fetch_only, only reads the settings: 0 = read (res->remote empty if there are none). err:
 * step that failed. */
int echofi_cloud_send(const echofi_net_t *net, echofi_auth_t *a, const echofi_event_t *e, echofi_cloud_res_t *res,
                      char *err, size_t err_max);

/* Where a downloaded file goes. begin gets the total size; both return 0 to go on. */
typedef struct {
    void *ctx;
    int (*begin)(void *ctx, uint32_t total);
    int (*data)(void *ctx, const uint8_t *d, uint32_t n);
} echofi_sink_t;

#define ECHOFI_CHUNK 4096u

/* Downloads https://host/path in ECHOFI_CHUNK ranges over one connection, so no TLS record has to
 * be bigger than our buffer. 0 = the whole file went to the sink. */
int echofi_cloud_download(const echofi_net_t *net, const char *host, const char *path, const echofi_sink_t *sink,
                          char *err, size_t err_max);

#endif
