/* Texto para o JSON das respostas, sem cortar um caractere UTF-8 ao meio. */
#ifndef ECHOFI_TEXT_H
#define ECHOFI_TEXT_H
#include <stddef.h>

size_t efb_json_escape(char *dst, size_t max, const char *src); /* "..." sem as aspas; devolve o tamanho */

/* Tira do fim um caractere UTF-8 que ficou pela metade (snprintf corta por byte). */
void echofi_utf8_trim(char *s);

#endif
