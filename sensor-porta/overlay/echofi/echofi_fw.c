#include "echofi_fw.h"

#include <string.h>

#include "mbedtls/ecdsa.h"
#include "mbedtls/sha256.h"

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

/* writes the sector in f->sector, without the header (which stays in f->head) */
static void flush(echofi_fw *f, uint32_t off, uint32_t n)
{
    uint32_t skip = 0;
    memset(f->sector + n, 0xff, ECHOFI_FW_SECTOR - n);
    f->io->erase(f->start + off);
    if (off == 0) {
        memcpy(f->head, f->sector, ECHOFI_FW_HEAD);
        skip = ECHOFI_FW_HEAD;
    }
    f->io->write(f->start + off + skip, f->sector + skip, ECHOFI_FW_SECTOR - skip);
}

echofi_fw_err echofi_fw_begin(echofi_fw *f, const echofi_fw_io *io, uint32_t start, uint32_t limit, uint32_t total,
                              uint8_t *sector)
{
    memset(f, 0, sizeof(*f));
    f->io = io;
    f->start = start;
    f->sector = sector;
    f->failed = 1;
    if (!sector) return ECHOFI_FW_EMEMORY;
    if (limit <= start || total > limit - start) return ECHOFI_FW_ESIZE;
    f->total = total;
    f->max = total ? total : limit - start;
    io->erase(start);
    f->failed = 0;
    return ECHOFI_FW_OK;
}

void echofi_fw_data(echofi_fw *f, const uint8_t *d, uint32_t n)
{
    if (f->failed) return;
    if (n > f->max - f->got) {
        f->failed = 1;
        return;
    }
    while (n) {
        uint32_t used = f->got % ECHOFI_FW_SECTOR;
        uint32_t k = ECHOFI_FW_SECTOR - used;
        if (k > n) k = n;
        memcpy(f->sector + used, d, k);
        d += k;
        n -= k;
        f->got += k;
        if (used + k == ECHOFI_FW_SECTOR) flush(f, f->got - ECHOFI_FW_SECTOR, ECHOFI_FW_SECTOR);
    }
}

/* reading of the received file: the start comes from RAM, the rest from flash */
static void get(echofi_fw *f, uint32_t off, uint8_t *d, uint32_t n)
{
    if (off < ECHOFI_FW_HEAD) {
        uint32_t k = ECHOFI_FW_HEAD - off;
        if (k > n) k = n;
        memcpy(d, f->head + off, k);
        off += k;
        d += k;
        n -= k;
    }
    if (n) f->io->read(f->start + off, d, n);
}

static echofi_fw_err verify(echofi_fw *f, const uint8_t *key, uint32_t min_level)
{
    uint8_t t[ECHOFI_FW_TRAILER], hash[32];
    uint32_t len = f->got - ECHOFI_FW_TRAILER, off;
    mbedtls_sha256_context sha;
    mbedtls_ecp_group grp;
    mbedtls_ecp_point q;
    mbedtls_mpi r, s;
    int ret;

    get(f, len, t, sizeof(t));
    if (memcmp(t, "EFS1", 4) || le32(t + 8) != len) return ECHOFI_FW_EUNSIGNED;
    if (le32(f->head + 88) > len - ECHOFI_FW_HEAD) return ECHOFI_FW_EFORMAT;
    if (le32(t + 4) < min_level) return ECHOFI_FW_ELEVEL;

    mbedtls_sha256_init(&sha);
    ret = mbedtls_sha256_starts_ret(&sha, 0);
    /* the work sector is free now: use it as the read buffer */
    for (off = 0; !ret && off < len; off += ECHOFI_FW_SECTOR) {
        uint32_t k = len - off < ECHOFI_FW_SECTOR ? len - off : ECHOFI_FW_SECTOR;
        get(f, off, f->sector, k);
        ret = mbedtls_sha256_update_ret(&sha, f->sector, k);
    }
    if (!ret) ret = mbedtls_sha256_update_ret(&sha, t, 12);
    if (!ret) ret = mbedtls_sha256_finish_ret(&sha, hash);
    mbedtls_sha256_free(&sha);
    if (ret) return ECHOFI_FW_EMEMORY;

    mbedtls_ecp_group_init(&grp);
    mbedtls_ecp_point_init(&q);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    ret = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_SECP256R1);
    if (!ret) ret = mbedtls_ecp_point_read_binary(&grp, &q, key, 65);
    if (!ret) ret = mbedtls_mpi_read_binary(&r, t + 12, 32);
    if (!ret) ret = mbedtls_mpi_read_binary(&s, t + 44, 32);
    if (!ret) ret = mbedtls_ecdsa_verify(&grp, hash, sizeof(hash), &q, &r, &s);
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&q);
    mbedtls_ecp_group_free(&grp);
    if (ret == MBEDTLS_ERR_MPI_ALLOC_FAILED || ret == MBEDTLS_ERR_ECP_ALLOC_FAILED) return ECHOFI_FW_EMEMORY;
    if (ret) return ECHOFI_FW_ESIGNATURE;
    if (f->need_version) {
        uint8_t v[8];
        get(f, len - sizeof(v), v, sizeof(v));
        if (memcmp(v, "EFV1", 4) || le32(v + 4) != f->need_version) return ECHOFI_FW_EVERSION;
    }
    return ECHOFI_FW_OK;
}

static int write_head(echofi_fw *f);

echofi_fw_err echofi_fw_end(echofi_fw *f, const uint8_t *key, uint32_t min_level, int trial)
{
    echofi_fw_err e = ECHOFI_FW_OK;
    uint32_t rest = f->got % ECHOFI_FW_SECTOR;

    if (f->failed) return ECHOFI_FW_ESIZE;
    f->failed = 1; /* one begin is worth one end */
    if (f->total && f->got != f->total) return ECHOFI_FW_EINCOMPLETE;
    if (f->got < ECHOFI_FW_HEAD + ECHOFI_FW_TRAILER) return ECHOFI_FW_EFORMAT;
    if (rest) flush(f, f->got - rest, rest);
    if (memcmp(f->head, "RBL\0", 4)) return ECHOFI_FW_EFORMAT;

    if (key) e = verify(f, key, min_level);
    else if (f->need_version) e = ECHOFI_FW_ESIGNATURE;
    if (e != ECHOFI_FW_OK && (!trial || f->need_version)) return e;

    return write_head(f) ? e : ECHOFI_FW_EFLASH;
}

/* Writes the header and checks it. If it doesn't match, redoes the whole first sector (the rest is
 * read back from flash before erasing), up to HEAD_TRIES times. On giving up, erases: nothing there
 * may be applied. */
#define HEAD_TRIES 3
static int write_head(echofi_fw *f)
{
    uint32_t rest = (f->got < ECHOFI_FW_SECTOR ? f->got : ECHOFI_FW_SECTOR) - ECHOFI_FW_HEAD;
    uint8_t back[ECHOFI_FW_HEAD];
    for (int t = 1;; t++) {
        f->io->write(f->start, f->head, ECHOFI_FW_HEAD);
        f->io->read(f->start, back, sizeof(back));
        if (!memcmp(back, f->head, ECHOFI_FW_HEAD)) return 1;
        if (t == 1) f->io->read(f->start + ECHOFI_FW_HEAD, f->sector, rest);
        f->io->erase(f->start);
        if (t == HEAD_TRIES) return 0;
        f->io->write(f->start + ECHOFI_FW_HEAD, f->sector, rest);
    }
}

const char *echofi_fw_reason(echofi_fw_err e)
{
    switch (e) {
    case ECHOFI_FW_OK: return "ok";
    case ECHOFI_FW_ESIZE: return "arquivo grande demais";
    case ECHOFI_FW_EINCOMPLETE: return "envio incompleto";
    case ECHOFI_FW_EFORMAT: return "nao e um arquivo .rbl";
    case ECHOFI_FW_EUNSIGNED: return "arquivo sem assinatura";
    case ECHOFI_FW_ELEVEL: return "versao antiga bloqueada";
    case ECHOFI_FW_ESIGNATURE: return "assinatura nao confere";
    case ECHOFI_FW_EFLASH: return "falha na memoria";
    case ECHOFI_FW_EVERSION: return "versao diferente da pedida";
    default: return "falta de memoria";
    }
}
