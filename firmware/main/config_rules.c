#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool config_ipv4_valid(const char *s)
{
    int parts = 0;
    const char *p = s;
    while (*p) {
        if (!isdigit((unsigned char) *p)) return false;
        int v = 0, digits = 0;
        while (isdigit((unsigned char) *p)) {
            v = v * 10 + (*p - '0');
            if (++digits > 3 || v > 255) return false;
            p++;
        }
        parts++;
        if (*p == '.') {
            p++;
            if (!*p) return false;
        } else if (*p) {
            return false;
        }
    }
    return parts == 4;
}

bool config_validate(const echofi_config_t *c, const char **why)
{
    const char *dummy;
    if (!why) why = &dummy;
    size_t sl = strnlen(c->ssid, sizeof c->ssid);
    if (sl == 0 || sl >= sizeof c->ssid) { *why = "SSID vazio ou grande demais (máx. 32)"; return false; }
    size_t pl = strnlen(c->pass, sizeof c->pass);
    if (pl >= sizeof c->pass) { *why = "senha grande demais (máx. 64)"; return false; }
    if (pl != 0 && pl < 8) { *why = "senha WPA precisa de 8 a 64 caracteres (ou vazia para rede aberta)"; return false; }
    if (!config_ipv4_valid(c->air_ip)) { *why = "IP do ar inválido"; return false; }
    if (c->interval_s < CONFIG_INTERVAL_MIN_S || c->interval_s > CONFIG_INTERVAL_MAX_S) {
        *why = "ciclo deve ficar entre 1 e 120 minutos"; return false;
    }
    if (c->recheck_s < CONFIG_RECHECK_MIN_S || c->recheck_s > CONFIG_RECHECK_MAX_S) {
        *why = "espera deve ficar entre 30 s e 30 minutos"; return false;
    }
    if (c->quiet_start_h > 23 || c->quiet_end_h > 23) { *why = "hora da pausa deve ser 0 a 23"; return false; }
    if (c->volume_pct < 1 || c->volume_pct > 100) { *why = "volume deve ser 1 a 100"; return false; }
    return true;
}

static int hexval(int ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int config_form_get(const char *body, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *p = body;
    while (*p) {
        const char *end = strchr(p, '&');
        size_t seg = end ? (size_t) (end - p) : strlen(p);
        if (seg > kl && strncmp(p, key, kl) == 0 && p[kl] == '=') {
            size_t o = 0;
            for (const char *q = p + kl + 1; q < p + seg; q++) {
                char ch = *q;
                if (ch == '+') {
                    ch = ' ';
                } else if (ch == '%') {
                    if (q + 2 >= p + seg) return -1;
                    int h = hexval(q[1]), l = hexval(q[2]);
                    if (h < 0 || l < 0) return -1;
                    ch = (char) (h * 16 + l);
                    q += 2;
                }
                if (o + 1 >= n) return -1;
                out[o++] = ch;
            }
            out[o] = 0;
            return (int) o;
        }
        if (!end) break;
        p = end + 1;
    }
    return -1;
}

static bool parse_uint(const char *s, long lo, long hi, long *out)
{
    if (!*s) return false;
    char *e;
    long v = strtol(s, &e, 10);
    if (*e || v < lo || v > hi) return false;
    *out = v;
    return true;
}

bool config_apply_form(echofi_config_t *c, const char *body, const char **why)
{
    const char *dummy;
    if (!why) why = &dummy;
    echofi_config_t n = *c;
    char v[96];
    long x;

    if (config_form_get(body, "ssid", v, sizeof v) >= 0) {
        if (strlen(v) >= sizeof n.ssid) { *why = "SSID grande demais (máx. 32)"; return false; }
        strcpy(n.ssid, v);
    }
    int pl = config_form_get(body, "pass", v, sizeof v);
    if (pl > 0) {
        if (strlen(v) >= sizeof n.pass) { *why = "senha grande demais (máx. 64)"; return false; }
        strcpy(n.pass, v);
    } else if (pl == 0 && config_form_get(body, "open", v, sizeof v) >= 0) {
        n.pass[0] = 0; /* caixa "rede aberta" marcada */
    }
    if (config_form_get(body, "air_ip", v, sizeof v) >= 0) {
        if (!config_ipv4_valid(v)) { *why = "IP do ar inválido"; return false; }
        strcpy(n.air_ip, v);
    }
    if (config_form_get(body, "interval_min", v, sizeof v) >= 0) {
        if (!parse_uint(v, 1, 120, &x)) { *why = "ciclo deve ficar entre 1 e 120 minutos"; return false; }
        n.interval_s = (uint32_t) x * 60;
    }
    if (config_form_get(body, "recheck_min", v, sizeof v) >= 0) {
        if (!parse_uint(v, 1, 30, &x)) { *why = "espera deve ficar entre 1 e 30 minutos"; return false; }
        n.recheck_s = (uint32_t) x * 60;
    }
    if (config_form_get(body, "quiet_start", v, sizeof v) >= 0) {
        if (!parse_uint(v, 0, 23, &x)) { *why = "hora da pausa deve ser 0 a 23"; return false; }
        n.quiet_start_h = (uint8_t) x;
    }
    if (config_form_get(body, "quiet_end", v, sizeof v) >= 0) {
        if (!parse_uint(v, 0, 23, &x)) { *why = "hora da pausa deve ser 0 a 23"; return false; }
        n.quiet_end_h = (uint8_t) x;
    }
    if (config_form_get(body, "volume", v, sizeof v) >= 0) {
        if (!parse_uint(v, 1, 100, &x)) { *why = "volume deve ser 1 a 100"; return false; }
        n.volume_pct = (uint8_t) x;
    }
    if (!config_validate(&n, why)) return false;
    *c = n;
    return true;
}

void config_html_escape(const char *in, char *out, size_t n)
{
    size_t o = 0;
    if (n == 0) return;
    for (; *in; in++) {
        const char *rep = NULL;
        switch (*in) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'': rep = "&#39;"; break;
        }
        size_t len = rep ? strlen(rep) : 1;
        if (o + len + 1 > n) break;
        if (rep) memcpy(out + o, rep, len); else out[o] = *in;
        o += len;
    }
    out[o] = 0;
}
