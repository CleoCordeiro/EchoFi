/* echofi_text.c: escape para JSON e corte sem partir um caractere UTF-8. */
#include <stdio.h>
#include <string.h>

#include "echofi_text.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

int main(void)
{
    char o[64], s[64];
    efb_json_escape(o, sizeof o, "Casa \"do\" Cléo\\\n");
    CHECK(!strcmp(o, "Casa \\\"do\\\" Cléo\\\\\\u000a"));
    /* em qualquer tamanho de saída, o que sai é um começo do texto com caracteres inteiros */
    for (size_t max = 1; max < 24; max++) {
        size_t n = efb_json_escape(o, max, "aé€𝄞é€𝄞");
        CHECK(n == strlen(o) && n < max && !strncmp(o, "aé€𝄞é€𝄞", n));
        CHECK(!n || ((unsigned char) "aé€𝄞é€𝄞"[n] & 0xC0) != 0x80);
    }
    const char *full = "não€𝄞";
    for (size_t len = 0; len <= strlen(full); len++) {
        snprintf(s, len + 1, "%s", full);
        echofi_utf8_trim(s);
        CHECK(!strncmp(s, full, strlen(s)) && ((unsigned char) full[strlen(s)] & 0xC0) != 0x80);
    }
    printf(fails ? "%d falhas\n" : "test_text: ok\n", fails);
    return fails != 0;
}
