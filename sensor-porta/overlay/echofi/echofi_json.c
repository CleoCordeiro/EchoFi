#include "echofi_json.h"

#include <string.h>

static const char *skip_space(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

const char *echofi_json_value(const char *json, const char *key)
{
    size_t k = strlen(key);
    for (const char *p = json; (p = strchr(p, '"')) != NULL; p++) {
        if (strncmp(p + 1, key, k) || p[1 + k] != '"') continue;
        const char *v = p + k + 2;
        v = skip_space(v);
        if (*v != ':') continue;
        return skip_space(v + 1);
    }
    return NULL;
}

int echofi_json_str(const char *json, const char *key, char *out, size_t max)
{
    const char *v = echofi_json_value(json, key);
    if (!v || *v != '"') return -1;
    v++;
    const char *end = strchr(v, '"');
    if (!end || (size_t) (end - v) >= max || memchr(v, '\\', (size_t) (end - v))) return -1;
    memcpy(out, v, (size_t) (end - v));
    out[end - v] = 0;
    return 0;
}
