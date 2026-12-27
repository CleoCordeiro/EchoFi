/* Text for the response JSON, without cutting a UTF-8 character in half. */
#ifndef ECHOFI_TEXT_H
#define ECHOFI_TEXT_H
#include <stddef.h>

size_t efb_json_escape(char *dst, size_t max, const char *src); /* "..." without the quotes; returns the size */

/* Removes from the end a UTF-8 character left in half (snprintf cuts by byte). */
void echofi_utf8_trim(char *s);

#endif
