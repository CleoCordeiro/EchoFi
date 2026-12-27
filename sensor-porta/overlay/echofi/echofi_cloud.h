/* Sends the sensor state to Firebase (format in docs/firebase.md). Portable: the network comes in
 * through functions (tested on the PC in host/test_cloud.c). The HTTPS connection is reused between
 * requests to the same host. */
#ifndef ECHOFI_CLOUD_H
#define ECHOFI_CLOUD_H
#include <stddef.h>
#include <stdint.h>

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
    const char *ip;    /* NULL or "" = don't send */
    int door;          /* 1 open, 0 closed, -1 don't send */
    int door_changed;  /* 1 = update door_at */
    int battery_mv;    /* <0 = don't send */
    int battery_pct;
    int air;           /* 0 nothing, 1 turned off, 2 failed */
    unsigned wakes;    /* wake-ups since the record exists (0 = don't send the three) */
    unsigned awake_s;  /* seconds awake in the previous cycle */
    int reason;        /* reason for this wake-up: 0 power-on, 1 restart, 3 pin, 4 timer */
    uint32_t applied;  /* version of the applied settings, still to be confirmed in the database (0 = nothing) */
    int fetch_only;    /* 1 = only read the settings (before turning the air off); the fields above are not sent */
} echofi_event_t;

typedef struct {
    void *ctx;
    int (*open)(void *ctx, const char *host); /* DNS + TCP on port 443; 0 = ok */
    void (*close)(void *ctx);
    mbedtls_ssl_send_t *send;                 /* receive ctx */
    mbedtls_ssl_recv_timeout_t *recv;
    uint32_t (*millis)(void);
    int (*stop)(void *ctx);                   /* 1 = give up now (the air conditioner has priority) */
} echofi_net_t;

/* PATCH JSON. Returns the size or -1. */
int echofi_cloud_body(char *out, size_t max, const echofi_event_t *e);

#define ECHOFI_REMOTE_MAX 256

typedef struct {
    int auth_changed;                /* 1 = `a` changed (store it, even if the upload fails) */
    int reported;                    /* 1 = `applied` was written */
    char remote[ECHOFI_REMOTE_MAX];  /* settings/<id> as received; "" = no response or no settings */
} echofi_cloud_res_t;

/* settings "version": 1 to 4294967295; 0 = absent or invalid. */
uint32_t echofi_version_from_json(const char *json);

/* Text value of "key" in a simple JSON (no escapes). 0 = ok. */
int echofi_json_str(const char *json, const char *key, char *out, size_t max);

/* "owner" in a configuration JSON: 1 = present and valid (may be ""), 0 = absent, -1 = invalid. */
int echofi_owner_from_json(const char *json, char out[ECHOFI_UID_MAX]);

/* Creates the account or renews the token if needed, sends the event and, on the same connection,
 * confirms `applied` and reads the settings. 0 = event written (the two extras may fail: see res).
 * With fetch_only, only reads the settings: 0 = read (res->remote empty if there are none). err:
 * step that failed. */
int echofi_cloud_send(const echofi_net_t *net, echofi_auth_t *a, const echofi_event_t *e,
                      echofi_cloud_res_t *res, char *err, size_t err_max);

#endif
