#include "echofi_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void echofi_settings_defaults(echofi_settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->port = 49154;
    echofi_cfg_defaults(&s->rule);
}

static int is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

static int valid_di(const char *d)
{
    if (d[0] == 0) return 1; /* nenhum */
    if (strlen(d) != 36) return 0;
    for (int i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (d[i] != '-') return 0; }
        else if (!is_hex(d[i])) return 0;
    }
    return 1;
}

static int valid_ip(const char *ip)
{
    if (ip[0] == 0) return 1;
    int parts = 0, v = -1;
    for (const char *p = ip;; p++) {
        if (*p >= '0' && *p <= '9') {
            v = (v < 0 ? 0 : v * 10) + (*p - '0');
            if (v > 255) return 0;
        } else if (*p == '.' || *p == 0) {
            if (v < 0) return 0;
            parts++;
            v = -1;
            if (*p == 0) break;
        } else {
            return 0;
        }
    }
    return parts == 4;
}

int echofi_settings_valid(const echofi_settings_t *s)
{
    return valid_di(s->di) && valid_ip(s->ip) && s->port >= 1 &&
           s->rule.wait_s >= ECHOFI_WAIT_MIN_S && s->rule.wait_s <= ECHOFI_WAIT_MAX_S &&
           s->rule.retry_s >= ECHOFI_RETRY_MIN_S && s->rule.retry_s <= ECHOFI_RETRY_MAX_S &&
           s->rule.max_tries >= 1 && s->rule.max_tries <= ECHOFI_TRIES_MAX && s->door_inv <= 1;
}

int echofi_settings_to_json(const echofi_settings_t *s, char *out, size_t max)
{
    int n = snprintf(out, max,
                     "{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"wait_s\":%u,\"retry_s\":%u,\"max_tries\":%u,\"door_inv\":%u}",
                     s->di, s->ip, (unsigned) s->port, (unsigned) s->rule.wait_s,
                     (unsigned) s->rule.retry_s, (unsigned) s->rule.max_tries, (unsigned) s->door_inv);
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

/* Acha "key": e devolve o ponteiro para o valor (depois dos dois pontos e espaços). */
static const char *find_val(const char *j, const char *key)
{
    char pat[24];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(j, pat);
    if (!p) return NULL;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static int get_str(const char *j, const char *key, char *dst, size_t max, int *found)
{
    const char *p = find_val(j, key);
    *found = 0;
    if (!p) return 0;
    if (*p != '"') return -1;
    p++;
    size_t n = 0;
    while (p[n] && p[n] != '"') {
        if (p[n] == '\\') return -1; /* nenhum campo precisa de escape */
        n++;
    }
    if (p[n] != '"' || n >= max) return -1;
    memcpy(dst, p, n);
    dst[n] = 0;
    *found = 1;
    return 0;
}

static int get_uint(const char *j, const char *key, unsigned *dst, int *found)
{
    const char *p = find_val(j, key);
    *found = 0;
    if (!p) return 0;
    if (*p < '0' || *p > '9') return -1;
    unsigned long v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (unsigned long) (*p - '0');
        if (v > 1000000UL) return -1;
        p++;
    }
    *dst = (unsigned) v;
    *found = 1;
    return 0;
}

int echofi_settings_from_json(echofi_settings_t *s, const char *json)
{
    echofi_settings_t t = *s;
    int f;
    unsigned u;
    if (get_str(json, "di", t.di, sizeof t.di, &f) < 0) return -1;
    if (get_str(json, "ip", t.ip, sizeof t.ip, &f) < 0) return -1;
    if (get_uint(json, "port", &u, &f) < 0) return -1;
    if (f) { if (u > 65535) return -1; t.port = (uint16_t) u; }
    if (get_uint(json, "wait_s", &u, &f) < 0) return -1;
    if (f) t.rule.wait_s = u;
    if (get_uint(json, "retry_s", &u, &f) < 0) return -1;
    if (f) t.rule.retry_s = u;
    if (get_uint(json, "max_tries", &u, &f) < 0) return -1;
    if (f) { if (u > 255) return -1; t.rule.max_tries = (uint8_t) u; }
    if (get_uint(json, "door_inv", &u, &f) < 0) return -1;
    if (f) { if (u > 1) return -1; t.door_inv = (uint8_t) u; }
    if (!echofi_settings_valid(&t)) return -1;
    *s = t;
    return 0;
}

static int get_pin(const char *json, const char *key, uint32_t mask, int *pin)
{
    unsigned u;
    int f;
    if (get_uint(json, key, &u, &f) < 0) return -1;
    if (!f) return 0;
    if (u == ECHOFI_PIN_NONE) { *pin = -1; return 0; }
    if (u > 31 || !((mask >> u) & 1)) return -1;
    *pin = (int) u;
    return 0;
}

int echofi_pins_from_json(echofi_pins_t *p, const char *json, uint32_t mask)
{
    echofi_pins_t t = *p;
    unsigned u;
    int f;
    if (get_pin(json, "door_pin", mask, &t.door) < 0 || get_pin(json, "btn_pin", mask, &t.btn) < 0) return -1;
    if (get_uint(json, "door_pull", &u, &f) < 0) return -1;
    if (f) { if (u > 2) return -1; t.pull = (int) u; }
    if (t.door >= 0 && t.door == t.btn) return -1;
    *p = t;
    return 0;
}
