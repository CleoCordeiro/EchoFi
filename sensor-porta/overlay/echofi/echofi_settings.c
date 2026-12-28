#include "echofi_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "echofi_coap.h"
#include "echofi_json.h"

void echofi_settings_defaults(echofi_settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->port = ECHOFI_DTLS_PORT;
    echofi_cfg_defaults(&s->rule);
}

static int is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

static int valid_di(const char *d)
{
    if (d[0] == 0) return 1; /* none */
    if (strlen(d) != 36) return 0;
    for (int i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (d[i] != '-') return 0;
        } else if (!is_hex(d[i])) return 0;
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
    return valid_di(s->di) && valid_ip(s->ip) && s->port >= 1 && s->rule.wait_s >= ECHOFI_WAIT_MIN_S &&
           s->rule.wait_s <= ECHOFI_WAIT_MAX_S && s->rule.retry_s >= ECHOFI_RETRY_MIN_S &&
           s->rule.retry_s <= ECHOFI_RETRY_MAX_S && s->rule.max_tries >= 1 && s->rule.max_tries <= ECHOFI_TRIES_MAX &&
           s->door_inv <= 1;
}

int echofi_settings_to_json(const echofi_settings_t *s, char *out, size_t max)
{
    int n = snprintf(
        out, max,
        "{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"wait_s\":%u,\"retry_s\":%u,\"max_tries\":%u,\"door_inv\":%u}",
        s->di, s->ip, (unsigned) s->port, (unsigned) s->rule.wait_s, (unsigned) s->rule.retry_s,
        (unsigned) s->rule.max_tries, (unsigned) s->door_inv);
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int get_str(const char *j, const char *key, char *dst, size_t max, int *found)
{
    const char *p = echofi_json_value(j, key);
    *found = 0;
    if (!p) return 0;
    if (*p != '"') return -1;
    p++;
    size_t n = 0;
    while (p[n] && p[n] != '"') {
        if (p[n] == '\\') return -1; /* no field needs escaping */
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
    const char *p = echofi_json_value(j, key);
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
    if (f) {
        if (u > 65535) return -1;
        t.port = (uint16_t) u;
    }
    if (get_uint(json, "wait_s", &u, &f) < 0) return -1;
    if (f) t.rule.wait_s = u;
    if (get_uint(json, "retry_s", &u, &f) < 0) return -1;
    if (f) t.rule.retry_s = u;
    if (get_uint(json, "max_tries", &u, &f) < 0) return -1;
    if (f) {
        if (u > 255) return -1;
        t.rule.max_tries = (uint8_t) u;
    }
    if (get_uint(json, "door_inv", &u, &f) < 0) return -1;
    if (f) {
        if (u > 1) return -1;
        t.door_inv = (uint8_t) u;
    }
    if (!echofi_settings_valid(&t)) return -1;
    *s = t;
    return 0;
}

int echofi_settings_from_remote(echofi_settings_t *s, const char *json)
{
    echofi_settings_t got = *s, t = *s;
    got.ip[0] = 0; /* only an address that came in this answer counts */
    got.port = 49154;
    if (echofi_settings_from_json(&got, json) != 0) return -1;
    t.rule = got.rule;
    if (strcmp(got.di, s->di)) {
        strcpy(t.di, got.di);
        t.ip[0] = 0;
        t.port = 49154;
    }
    if (got.ip[0]) { /* where the phone found it: try there first, the search stays as the fallback */
        strcpy(t.ip, got.ip);
        t.port = got.port;
    }
    *s = t;
    return 0;
}

static int get_pin(const char *json, const char *key, uint32_t mask, int *pin)
{
    unsigned u;
    int f;
    if (get_uint(json, key, &u, &f) < 0) return -1;
    if (!f) return 0;
    if (u == ECHOFI_PIN_NONE) {
        *pin = -1;
        return 0;
    }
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
    if (f) {
        if (u > 2) return -1;
        t.pull = (int) u;
    }
    if (t.door >= 0 && t.door == t.btn) return -1;
    *p = t;
    return 0;
}

static int hex4(const char *s)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        int d = c >= '0' && c <= '9'   ? c - '0'
                : c >= 'a' && c <= 'f' ? c - 'a' + 10
                : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                       : -1;
        if (d < 0) return -1;
        v = v << 4 | d;
    }
    return v;
}

size_t echofi_name_from_json(const char *json, const char *di, char *out, size_t max)
{
    if (!max) return 0;
    out[0] = 0;
    if (!json || !di || strlen(di) != 36) return 0;
    for (const char *p = json; (p = strstr(p, di)) != NULL; p += 36) {
        if (p == json || p[-1] != '"' || p[36] != '"') continue;
        const char *s = p + 37;
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
        if (*s++ != ':') continue;
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
        if (*s++ != '"') continue;
        size_t n = 0;
        int full = 0;
        while (*s && *s != '"') {
            char u[4];
            size_t k = 1;
            unsigned char ch = (unsigned char) *s;
            if (ch == '\\') {
                s++;
                if (*s == 'u') {
                    int v = hex4(s + 1);
                    if (v < 0) break;
                    s += 5;
                    if (v < 0x20 || (v >= 0xD800 && v < 0xE000))
                        continue; /* control character and emoji in a pair: out */
                    if (v < 0x80) u[0] = (char) v;
                    else if (v < 0x800) {
                        u[0] = (char) (0xC0 | v >> 6);
                        u[1] = (char) (0x80 | (v & 63));
                        k = 2;
                    } else {
                        u[0] = (char) (0xE0 | v >> 12);
                        u[1] = (char) (0x80 | (v >> 6 & 63));
                        u[2] = (char) (0x80 | (v & 63));
                        k = 3;
                    }
                } else if (*s == '"' || *s == '\\' || *s == '/') u[0] = *s++;
                else if (*s) {
                    s++;
                    continue;
                } else break;
            } else {
                k = ch < 0x80 ? 1 : (ch & 0xE0) == 0xC0 ? 2 : (ch & 0xF0) == 0xE0 ? 3 : (ch & 0xF8) == 0xF0 ? 4 : 0;
                size_t j = 0;
                for (; j < k && (j == 0 || ((unsigned char) s[j] & 0xC0) == 0x80); j++) u[j] = s[j];
                if (!k || j < k || ch < 0x20) {
                    s++;
                    continue;
                } /* stray byte */
                s += k;
            }
            if (full || n + k >= max) {
                full = 1;
                continue;
            }
            memcpy(out + n, u, k);
            n += k;
        }
        if (*s != '"') n = 0; /* truncated file */
        out[n] = 0;
        return n;
    }
    return 0;
}

/* Name stored for the di, cut at ECHOFI_NAME_CHARS and already escaped for JSON. */
static void json_name(const char *names, const char *di, char *out, size_t max)
{
    char raw[ECHOFI_NAME_CHARS * 4 + 1];
    size_t n = echofi_name_from_json(names, di, raw, sizeof raw), o = 0;
    for (size_t i = 0, chars = 0; i < n && o + 6 < max; i++) {
        if (((unsigned char) raw[i] & 0xC0) != 0x80 && ++chars > ECHOFI_NAME_CHARS) break;
        if (raw[i] == '"' || raw[i] == '\\') out[o++] = '\\';
        out[o++] = raw[i];
    }
    out[o] = 0;
}

int echofi_found_to_json(const echofi_found_t *f, int n, const char *names_json, const char *head, char *out,
                         size_t max)
{
    static const char fmt[] = "%s{\"di\":\"%s\",\"ip\":\"%s\",\"port\":%u,\"name\":\"%s\"}";
    int len = snprintf(out, max, "%s\"found\":[", head);
    if (len < 0 || (size_t) len + 3 > max) return -1;
    size_t later = 0; /* what the following ones take with the generic name */
    for (int i = 1; i < n; i++)
        later += (size_t) snprintf(NULL, 0, fmt, ",", f[i].di, f[i].ip, (unsigned) f[i].port, ECHOFI_GENERIC_NAME);
    for (int i = 0; i < n; i++) {
        char name[ECHOFI_NAME_CHARS * 6 + 1];
        const char *sep = i ? "," : "";
        json_name(names_json, f[i].di, name, sizeof name);
        const char *use = name[0] ? name : ECHOFI_GENERIC_NAME;
        size_t need = (size_t) snprintf(NULL, 0, fmt, sep, f[i].di, f[i].ip, (unsigned) f[i].port, use);
        if ((size_t) len + need + later + 3 > max) {
            use = ECHOFI_GENERIC_NAME;
            need = (size_t) snprintf(NULL, 0, fmt, sep, f[i].di, f[i].ip, (unsigned) f[i].port, use);
            if ((size_t) len + need + 3 > max) break;
        }
        len += snprintf(out + len, max - (size_t) len, fmt, sep, f[i].di, f[i].ip, (unsigned) f[i].port, use);
        if (i + 1 < n)
            later -= (size_t) snprintf(NULL, 0, fmt, ",", f[i + 1].di, f[i + 1].ip, (unsigned) f[i + 1].port,
                                       ECHOFI_GENERIC_NAME);
    }
    len += snprintf(out + len, max - (size_t) len, "]}");
    return len;
}

int echofi_battery_mv(int raw, int cal_1v, int cal_2v)
{
    if (raw <= 0 || cal_2v <= cal_1v) return -1;
    int mv = 2 * (1000 + (raw - cal_1v) * 1000 / (cal_2v - cal_1v));
    return mv > 0 ? mv : -1;
}

int echofi_battery_pct(int mv)
{
    if (mv < 0) return -1;
    if (mv <= 2400) return 0;
    if (mv >= 3000) return 100;
    return 100 - (3000 - mv) * 100 / 600;
}
