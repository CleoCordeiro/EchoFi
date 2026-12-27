#include "echofi_cloud.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/x509_crt.h"

#include "echofi_cloud_cfg.h"

#define REQ_MAX 2560
#define RSP_MAX 6144
#define DEADLINE_MS 15000 /* per request */
#define EXTRA_MS 5000 /* settings don't keep the sensor awake beyond this */
#define STEP_MS 250 /* how often it checks stop() */

static int append(char *out, size_t max, size_t *n, const char *s)
{
    size_t len = strlen(s);
    if (*n + len >= max) return -1;
    memcpy(out + *n, s, len + 1);
    *n += len;
    return 0;
}

int echofi_cloud_body(char *out, size_t max, const echofi_event_t *e)
{
    static const char *const now = "{\".sv\":\"timestamp\"}"; /* server time */
    char part[192];
    size_t n = 0;
    int bad = 0;
    snprintf(part, sizeof part, "{\"v\":1,\"owner\":\"%s\",\"seen_at\":%s", e->owner, now);
    bad |= append(out, max, &n, part);
    if (e->door >= 0) {
        snprintf(part, sizeof part, ",\"door\":\"%s\"", e->door ? "open" : "closed");
        bad |= append(out, max, &n, part);
        if (e->door_changed) {
            snprintf(part, sizeof part, ",\"door_at\":%s", now);
            bad |= append(out, max, &n, part);
        }
    }
    if (e->battery_mv >= 0) {
        snprintf(part, sizeof part, ",\"battery_mv\":%d,\"battery_pct\":%d", e->battery_mv, e->battery_pct);
        bad |= append(out, max, &n, part);
    }
    if (e->air) {
        snprintf(part, sizeof part, ",\"air_off\":\"%s\",\"air_off_at\":%s", e->air == 1 ? "ok" : "failed", now);
        bad |= append(out, max, &n, part);
    }
    if (e->ip && e->ip[0]) {
        snprintf(part, sizeof part, ",\"ip\":\"%.15s\"", e->ip);
        bad |= append(out, max, &n, part);
    }
    if (e->wakes) {
        snprintf(part, sizeof part, ",\"wakeups\":%u,\"awake_s\":%u,\"wake_reason\":%d", e->wakes, e->awake_s,
                 e->reason);
        bad |= append(out, max, &n, part);
    }
    if (e->fw) {
        snprintf(part, sizeof part, ",\"fw\":%u", e->fw);
        bad |= append(out, max, &n, part);
    }
    if (e->fw_req) {
        snprintf(part, sizeof part, ",\"fw_req\":%u,\"fw_state\":\"%s\",\"fw_err\":\"%.40s\"", (unsigned) e->fw_req,
                 e->fw_state ? e->fw_state : "", e->fw_err ? e->fw_err : "");
        bad |= append(out, max, &n, part);
    }
    bad |= append(out, max, &n, "}");
    return bad ? -1 : (int) n;
}

/* Start of the value of "key", after the colon; NULL if absent. */
int echofi_owner_from_json(const char *json, char out[ECHOFI_UID_MAX])
{
    if (!echofi_json_value(json, "owner")) return 0;
    char tmp[ECHOFI_UID_MAX];
    if (echofi_json_str(json, "owner", tmp, sizeof tmp) != 0) return -1;
    for (const char *p = tmp; *p; p++) /* Firebase uid: letters and digits */
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))) return -1;
    strcpy(out, tmp);
    return 1;
}

uint32_t echofi_version_from_json(const char *json)
{
    const char *v = echofi_json_value(json, "version");
    uint32_t n = 0;
    if (!v) return 0;
    for (; *v >= '0' && *v <= '9'; v++) {
        if (n > (UINT32_MAX - (uint32_t) (*v - '0')) / 10) return 0;
        n = n * 10 + (uint32_t) (*v - '0');
    }
    return *v == ',' || *v == '}' || *v == ' ' || *v == '\n' || *v == '\r' ? n : 0;
}

/* ---- TLS ---- */
typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    const char *host; /* connection open with this host; NULL = closed */
    uint32_t limit; /* deadline for each request, ms */
    char req[REQ_MAX];
    char rsp[RSP_MAX];
    size_t got; /* bytes in rsp */
} tls_t;

/* The login servers have an ECDSA certificate; the database one (firebaseio.com) only RSA. */
static const int SUITES[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
                             MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256, 0};

/* Repeats while it is only waiting. 0 = may continue. */
static int again(const echofi_net_t *net, const tls_t *t, int r, uint32_t t0)
{
    if (net->stop && net->stop(net->ctx)) return -1;
    if (net->millis() - t0 > t->limit) return -1;
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_TIMEOUT ? 0 : -1;
}

static void hang_up(const echofi_net_t *net, tls_t *t)
{
    if (!t->host) return;
    t->host = NULL;
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    mbedtls_x509_crt_free(&t->ca);
    mbedtls_ctr_drbg_free(&t->drbg);
    mbedtls_entropy_free(&t->entropy);
    net->close(net->ctx);
}

/* Opens and does the handshake. 0 = ready (t->host filled); otherwise closes everything. */
static int dial(const echofi_net_t *net, tls_t *t, const char *host, uint32_t t0, const char **step, int *code,
                unsigned *info)
{
    int r;
    *step = "rede";
    if (net->stop && net->stop(net->ctx)) return -1;
    if (net->open(net->ctx, host) != 0) return -1;

    t->host = host;
    mbedtls_ssl_init(&t->ssl);
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_x509_crt_init(&t->ca);
    mbedtls_entropy_init(&t->entropy);
    mbedtls_ctr_drbg_init(&t->drbg);

    *step = "preparar TLS";
    if ((r = mbedtls_ctr_drbg_seed(&t->drbg, mbedtls_entropy_func, &t->entropy, NULL, 0)) != 0 ||
        (r = mbedtls_x509_crt_parse(&t->ca, (const unsigned char *) echofi_fb_root_ca, sizeof echofi_fb_root_ca)) !=
            0 ||
        (r = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT)) != 0)
        goto fail;
    mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->drbg);
    mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&t->conf, &t->ca, NULL);
    mbedtls_ssl_conf_ciphersuites(&t->conf, SUITES);
    mbedtls_ssl_conf_min_version(&t->conf, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_read_timeout(&t->conf, STEP_MS);
    if ((r = mbedtls_ssl_setup(&t->ssl, &t->conf)) != 0 || (r = mbedtls_ssl_set_hostname(&t->ssl, host)) != 0)
        goto fail;
    mbedtls_ssl_set_bio(&t->ssl, net->ctx, net->send, NULL, net->recv);

    *step = "handshake TLS";
    while ((r = mbedtls_ssl_handshake(&t->ssl)) != 0)
        if (again(net, t, r, t0)) {
            if (r == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE) *info = t->ssl.in_msg[1];
            else if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
                *info = (unsigned) mbedtls_ssl_get_verify_result(&t->ssl);
            goto fail;
        }
    return 0;
fail:
    *code = r < 0 ? r : 0;
    hang_up(net, t);
    return -1;
}

/* Sends t->req and reads one response. Returns the HTTP status or < 0. */
static int exchange(const echofi_net_t *net, tls_t *t, size_t req_len, uint32_t t0, const char **step, int *code)
{
    int r, status = -1;
    size_t got = 0;
    *step = "enviar";
    for (size_t off = 0; off < req_len; off += (size_t) (r > 0 ? r : 0)) {
        r = mbedtls_ssl_write(&t->ssl, (const unsigned char *) t->req + off, req_len - off);
        if (r <= 0 && again(net, t, r, t0)) goto fail;
    }

    *step = "resposta"; /* ends at the announced length, at a 204 with no body or when the server closes */
    for (;;) {
        r = mbedtls_ssl_read(&t->ssl, (unsigned char *) t->rsp + got, RSP_MAX - 1 - got);
        if (r > 0) {
            got += (size_t) r;
            t->rsp[got] = 0;
            const char *h = strstr(t->rsp, "\r\n\r\n");
            const char *cl = strstr(t->rsp, "Content-Length:");
            if (!cl) cl = strstr(t->rsp, "content-length:");
            if (h && got > 12 && !strncmp(t->rsp + 9, "204", 3)) break;
            if (h && cl && cl < h && got - (size_t) (h + 4 - t->rsp) >= strtoul(cl + 15, NULL, 10)) break;
            if (got == RSP_MAX - 1) break;
            continue;
        }
        if (r == 0 || r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == MBEDTLS_ERR_SSL_CONN_EOF) break;
        if (again(net, t, r, t0)) goto fail;
    }
    t->rsp[got] = 0;
    t->got = got;
    r = 0;
    if (got > 12 && !strncmp(t->rsp, "HTTP/1.", 7)) status = atoi(t->rsp + 9);
fail:
    *code = r < 0 ? r : 0;
    return status;
}

/* Sends t->req (already built, req_len bytes) and leaves the whole response in t->rsp. Reuses the
 * open connection to the same host; if the server closed it, opens another. keep = 0 closes at the
 * end. Returns the HTTP status or < 0; *step = step that failed, *code = mbedTLS error, *info =
 * server alert number or the reason the certificate was refused (0 = none). */
static int https(const echofi_net_t *net, tls_t *t, const char *host, size_t req_len, int keep, const char **step,
                 int *code, unsigned *info)
{
    uint32_t t0 = net->millis();
    int status = -1;
    *code = 0;
    *info = 0;
    if (t->host && strcmp(t->host, host)) hang_up(net, t);
    for (int reused = t->host != NULL;; reused = 0) {
        if (!t->host && dial(net, t, host, t0, step, code, info) != 0) break;
        status = exchange(net, t, req_len, t0, step, code);
        if (status >= 0) break;
        hang_up(net, t);
        if (!reused || (net->stop && net->stop(net->ctx))) break;
    }
    if (!keep || (status != 200 && status != 204 && status != 206)) hang_up(net, t);
    return status;
}

/* keep = 1: HTTP/1.1, the connection stays for the next request. body NULL = no body (GET). */
static size_t request(tls_t *t, const char *method, const char *host, const char *path_fmt, const char *a,
                      const char *b, const char *type, const char *body, int keep)
{
    int n = snprintf(t->req, REQ_MAX, "%s ", method);
    n += snprintf(t->req + n, REQ_MAX - n, path_fmt, a, b);
    if (n >= REQ_MAX) return 0;
    n += snprintf(t->req + n, REQ_MAX - n, " HTTP/1.%d\r\nHost: %s\r\n%s", keep, host,
                  keep ? "" : "Connection: close\r\n");
    if (n >= REQ_MAX) return 0;
    if (body)
        n += snprintf(t->req + n, REQ_MAX - n, "Content-Type: %s\r\nContent-Length: %u\r\n\r\n%s", type,
                      (unsigned) strlen(body), body);
    else n += snprintf(t->req + n, REQ_MAX - n, "\r\n");
    return n < REQ_MAX ? (size_t) n : 0;
}

/* New account (empty refresh) or new token. 0 = ok. */
static int auth(const echofi_net_t *net, tls_t *t, echofi_auth_t *a, int *changed, const char **step, int *code,
                unsigned *info)
{
    const int fresh = !a->refresh[0];
    const char *host = fresh ? ECHOFI_FB_SIGNUP_HOST : ECHOFI_FB_TOKEN_HOST;
    size_t n;
    if (fresh) {
        n = request(t, "POST", host, "/v1/accounts:signUp?key=%s%s", ECHOFI_FB_API_KEY, "", "application/json",
                    "{\"returnSecureToken\":true}", 0);
    } else {
        char *body = malloc(ECHOFI_REFRESH_MAX + 48);
        if (!body) return -1;
        snprintf(body, ECHOFI_REFRESH_MAX + 48, "grant_type=refresh_token&refresh_token=%s", a->refresh);
        n = request(t, "POST", host, "/v1/token?key=%s%s", ECHOFI_FB_API_KEY, "", "application/x-www-form-urlencoded",
                    body, 0);
        free(body);
    }
    if (!n) return -1;
    int status = https(net, t, host, n, 0, step, code, info);
    if (status < 0) return -1;
    if (status != 200) {
        /* account deleted or token revoked: next time create another one */
        if (!fresh && (strstr(t->rsp, "USER_NOT_FOUND") || strstr(t->rsp, "USER_DISABLED") ||
                       strstr(t->rsp, "INVALID_REFRESH_TOKEN") || strstr(t->rsp, "TOKEN_EXPIRED"))) {
            memset(a, 0, sizeof *a);
            *changed = 1;
        }
        *step = fresh ? "criar conta" : "renovar token";
        *code = status;
        return -1;
    }
    if (echofi_json_str(t->rsp, fresh ? "idToken" : "id_token", a->id_token, sizeof a->id_token) != 0 ||
        echofi_json_str(t->rsp, fresh ? "refreshToken" : "refresh_token", a->refresh, sizeof a->refresh) != 0 ||
        echofi_json_str(t->rsp, fresh ? "localId" : "user_id", a->uid, sizeof a->uid) != 0) {
        *step = "ler o token";
        return -1;
    }
    *changed = 1;
    return 0;
}

/* Stores in res the body of a settings/<id> response ("null" = none). */
static void take_remote(const tls_t *t, echofi_cloud_res_t *res)
{
    const char *body = strstr(t->rsp, "\r\n\r\n");
    if (body && body[4] == '{' && strlen(body + 4) < sizeof res->remote && body[strlen(body) - 1] == '}')
        strcpy(res->remote, body + 4);
}

/* After the event, without spoiling its result: confirms the applied settings and reads the current ones. */
static void extras(const echofi_net_t *net, tls_t *t, const echofi_auth_t *a, const echofi_event_t *e,
                   echofi_cloud_res_t *res)
{
    const char *step;
    int code;
    unsigned info;
    size_t n;
    t->limit = EXTRA_MS;
    if (e->applied) {
        char body[96];
        snprintf(body, sizeof body, "{\"applied\":%u,\"applied_at\":{\".sv\":\"timestamp\"}}", (unsigned) e->applied);
        n = request(t, "PATCH", ECHOFI_FB_DB_HOST, "/sensors/%s.json?print=silent&auth=%s", a->uid, a->id_token,
                    "application/json", body, 1);
        if (!n) return;
        int status = https(net, t, ECHOFI_FB_DB_HOST, n, 1, &step, &code, &info);
        res->reported = status == 200 || status == 204;
    }
    n = request(t, "GET", ECHOFI_FB_DB_HOST, "/settings/%s.json?auth=%s", a->uid, a->id_token, NULL, NULL, 0);
    if (!n || https(net, t, ECHOFI_FB_DB_HOST, n, 0, &step, &code, &info) != 200) return;
    take_remote(t, res);
}

/* The text of the failure, for the state. */
static void describe(char *err, size_t max, const char *step, int code, unsigned info)
{
    if (code == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE)
        snprintf(err, max, "%s -0x%04x alerta %u", step, (unsigned) -code, info);
    else if (code == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
        snprintf(err, max, "%s -0x%04x cert 0x%x", step, (unsigned) -code, info);
    else if (code < 0) snprintf(err, max, "%s -0x%04x", step, (unsigned) -code);
    else snprintf(err, max, "%s %d", step, code);
}

/* The request of this event: read the settings, or write the state. */
static size_t event_request(tls_t *t, const echofi_auth_t *a, const echofi_event_t *e, const char *body)
{
    if (e->fetch_only)
        return request(t, "GET", ECHOFI_FB_DB_HOST, "/settings/%s.json?auth=%s", a->uid, a->id_token, NULL, NULL, 0);
    return request(t, "PATCH", ECHOFI_FB_DB_HOST, "/sensors/%s.json?print=silent&auth=%s", a->uid, a->id_token,
                   "application/json", body, 1);
}

int echofi_cloud_send(const echofi_net_t *net, echofi_auth_t *a, const echofi_event_t *e, echofi_cloud_res_t *res,
                      char *err, size_t err_max)
{
    const char *step = "memória";
    int code = 0, ret = -1, renewed = 0;
    unsigned info = 0;
    char body[640];
    memset(res, 0, sizeof *res);
    tls_t *t = malloc(sizeof *t);
    if (t) t->host = NULL, t->limit = DEADLINE_MS;
    if (!t || echofi_cloud_body(body, sizeof body, e) < 0) goto out;
    if (!a->refresh[0] || !a->id_token[0]) {
        if (auth(net, t, a, &res->auth_changed, &step, &code, &info) != 0) goto out;
        renewed = 1;
    }
    for (;;) {
        size_t n = event_request(t, a, e, body);
        if (!n) {
            step = "montar pedido";
            goto out;
        }
        int status = https(net, t, ECHOFI_FB_DB_HOST, n, !e->fetch_only, &step, &code, &info);
        if (status == 200 || status == 204) {
            ret = 0;
            if (e->fetch_only) take_remote(t, res);
            else extras(net, t, a, e, res);
            break;
        }
        if (status == 401 && !renewed) { /* expired token */
            if (auth(net, t, a, &res->auth_changed, &step, &code, &info) != 0) goto out;
            renewed = 1;
            continue;
        }
        if (status >= 0) {
            step = e->fetch_only ? "ler ajustes" : "gravar";
            code = status;
        }
        break;
    }
out:
    if (t) hang_up(net, t);
    free(t);
    if (ret == 0) err[0] = 0;
    else describe(err, err_max, step, code, info);
    return ret;
}

/* Number after `name` in the response headers ("Content-Range: bytes a-b/total"); NULL if absent. */
static const char *header(const char *rsp, const char *end, const char *name, const char *lower)
{
    const char *h = strstr(rsp, name);
    if (!h) h = strstr(rsp, lower);
    return h && h < end ? h + strlen(name) : NULL;
}

int echofi_cloud_download(const echofi_net_t *net, const char *host, const char *path, const echofi_sink_t *sink,
                          char *err, size_t err_max)
{
    const char *step = "memória";
    int code = 0, ret = -1;
    unsigned info = 0;
    uint32_t off = 0, total = 0;
    tls_t *t = malloc(sizeof *t);
    if (t) t->host = NULL, t->limit = DEADLINE_MS;
    while (t && (!total || off < total)) {
        uint32_t last = off + ECHOFI_CHUNK - 1;
        if (total && last >= total) last = total - 1;
        int n = snprintf(t->req, REQ_MAX, "GET %s HTTP/1.1\r\nHost: %s\r\nRange: bytes=%u-%u\r\n\r\n", path, host,
                         (unsigned) off, (unsigned) last);
        if (n <= 0 || n >= REQ_MAX) {
            step = "montar pedido";
            break;
        }
        int status = https(net, t, host, (size_t) n, 1, &step, &code, &info);
        if (status != 206) {
            if (status >= 0) step = "baixar", code = status;
            break;
        }
        step = "arquivo";
        code = 0;
        const char *body = strstr(t->rsp, "\r\n\r\n");
        const char *range = body ? header(t->rsp, body, "Content-Range:", "content-range:") : NULL;
        const char *slash = range ? strchr(range, '/') : NULL;
        while (range && *range == ' ') range++;
        if (!slash || slash > body || strncmp(range, "bytes ", 6) || strtoul(range + 6, NULL, 10) != off) break;
        uint32_t all = (uint32_t) strtoul(slash + 1, NULL, 10);
        if (!total) {
            if (!all || sink->begin(sink->ctx, all) != 0) break;
            total = all;
            if (last >= total) last = total - 1;
        }
        body += 4;
        uint32_t len = last - off + 1;
        if (all != total || t->got - (size_t) (body - t->rsp) != len ||
            sink->data(sink->ctx, (const uint8_t *) body, len) != 0)
            break;
        off += len;
        if (off == total) ret = 0;
    }
    if (t) hang_up(net, t);
    free(t);
    if (ret == 0) err[0] = 0;
    else describe(err, err_max, step, code, info);
    return ret;
}
