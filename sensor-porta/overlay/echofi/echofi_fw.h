/* Update over Wi-Fi: only accepts firmware signed with our key.
 * File: .rbl package + 76-byte footer
 *   "EFS1" | level (u32 LE) | .rbl size (u32 LE) | ECDSA P-256 signature (r||s, 64)
 * The signature covers SHA-256(.rbl || the first 12 bytes of the footer).
 * The bootloader only applies what starts with the RBL header (96 bytes) in the OTA partition. Here
 * the header stays in RAM and is only written after everything has been checked: a power or Wi-Fi
 * loss, or a refused file, leave the current firmware as it is. */
#ifndef ECHOFI_FW_H
#define ECHOFI_FW_H

#include <stdint.h>

#define ECHOFI_FW_HEAD 96u /* RBL header */
#define ECHOFI_FW_TRAILER 76u
#define ECHOFI_FW_SECTOR 4096u

typedef struct {
    void (*erase)(uint32_t addr); /* one sector */
    void (*write)(uint32_t addr, const uint8_t *d, uint32_t n);
    void (*read)(uint32_t addr, uint8_t *d, uint32_t n);
} echofi_fw_io;

typedef enum {
    ECHOFI_FW_OK = 0,
    ECHOFI_FW_ESIZE, /* invalid or too large size */
    ECHOFI_FW_EINCOMPLETE, /* didn't arrive complete */
    ECHOFI_FW_EFORMAT, /* not a .rbl */
    ECHOFI_FW_EUNSIGNED, /* unsigned */
    ECHOFI_FW_ELEVEL, /* old version blocked */
    ECHOFI_FW_ESIGNATURE, /* signature doesn't match */
    ECHOFI_FW_EFLASH, /* what was read from flash is not what was written */
    ECHOFI_FW_EMEMORY,
    ECHOFI_FW_EVERSION /* not the version that was asked for */
} echofi_fw_err;

typedef struct {
    const echofi_fw_io *io;
    uint32_t start, total, max, got;
    uint8_t head[ECHOFI_FW_HEAD];
    uint8_t *sector; /* ECHOFI_FW_SECTOR bytes, from the caller */
    int failed;
    uint32_t need_version; /* set after begin: the signed "EFV1" mark must say this. Then a key is
                            * required and nothing is applied on failure, trial or not. 0 = any */
} echofi_fw;

/* total = file size (0 = unknown); limit = end of the OTA area. Erases the first sector: nothing
 * old there may be applied. */
echofi_fw_err echofi_fw_begin(echofi_fw *f, const echofi_fw_io *io, uint32_t start, uint32_t limit, uint32_t total,
                              uint8_t *sector);
void echofi_fw_data(echofi_fw *f, const uint8_t *d, uint32_t n);
/* Checks and, only if approved, writes the header (the bootloader starts seeing the package). key =
 * public point (65 bytes, 0x04...) or NULL (build without a key: no verification). trial != 0:
 * returns the verification result but applies anyway. */
echofi_fw_err echofi_fw_end(echofi_fw *f, const uint8_t *key, uint32_t min_level, int trial);
const char *echofi_fw_reason(echofi_fw_err e);

#endif
