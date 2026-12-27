/* Minimal reading of flat JSON objects (settings, Firebase answers). No escapes, no nesting rules. */
#ifndef ECHOFI_JSON_H
#define ECHOFI_JSON_H
#include <stddef.h>

/* The value of "key": (after the colon and spaces), or NULL. */
const char *echofi_json_value(const char *json, const char *key);

/* Text value of "key", without escapes. 0 = ok; -1 if missing, not a string or too long. */
int echofi_json_str(const char *json, const char *key, char *out, size_t max);

#endif
