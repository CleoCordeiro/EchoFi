/* Files in LittleFS and what the /api/lfs/ route lets through (tested on the PC in host/test_storage.c). */
#ifndef ECHOFI_STORAGE_H
#define ECHOFI_STORAGE_H

#define ECHOFI_NAMES_FILE "echofi/nomes.json"
#define ECHOFI_CERT_FILE "echofi/client.pem"
#define ECHOFI_KEY_FILE "echofi/client.key"
#define ECHOFI_UPLOAD_MAX 4096 /* largest file accepted by the route */

/* Replaces the file without removing it first: LittleFS only swaps the content on close, so running
 * out of space or losing power keeps the old one. Never delete to make room. 0 = written. */
int echofi_storage_write(const char *name, const void *data, int len);

/* Reads a fixed-size record. -1 if it doesn't exist or has another size (dst is left untouched). */
int echofi_storage_read_exact(const char *name, void *dst, int len);

/* Closed list of the /api/lfs/<path> route: only the names file can be read (never the key, the
 * Bluetooth password or the Firebase identity); writable: only the names and the air conditioner
 * certificate. */
int echofi_storage_web_allowed(const char *path, int write);

#endif
