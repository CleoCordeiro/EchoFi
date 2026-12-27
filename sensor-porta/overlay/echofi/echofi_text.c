#include "echofi_text.h"

#include <stdio.h>
#include <string.h>

/* bytes of the character that starts with c (1 for a stray or continuation byte) */
static size_t utf8_len(unsigned char c)
{
    return c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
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
    echofi_utf8_trim(dst);
    return strlen(dst);
}

void echofi_utf8_trim(char *s)
{
    size_t n = strlen(s), i = n;
    while (i && ((unsigned char) s[i - 1] & 0xC0) == 0x80) i--;
    if (i && n - (i - 1) < utf8_len((unsigned char) s[i - 1])) s[i - 1] = 0;
}
