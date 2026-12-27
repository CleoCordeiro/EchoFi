#include "echofi_storage.h"

#include <string.h>

#ifdef ECHOFI_HOST
#include "lfs.h"
extern lfs_t lfs;
int lfs_present(void);
void init_lfs(int create);
#else
#include "../../new_common.h"
#include "../../littlefs/our_lfs.h"
#endif

int echofi_storage_write(const char *name, const void *data, int len)
{
    lfs_file_t f;
    init_lfs(1);
    if (!lfs_present()) return -1;
    memset(&f, 0, sizeof f);
    if (lfs_file_open(&lfs, &f, name, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) < 0) return -1;
    int w = lfs_file_write(&lfs, &f, data, len);
    int c = lfs_file_close(&lfs, &f); /* after a write with an error, closing doesn't commit */
    return w == len && c >= 0 ? 0 : -1;
}

int echofi_storage_read_exact(const char *name, void *dst, int len)
{
    lfs_file_t f;
    char tmp[64]; /* the largest record has 16 bytes */
    if (!lfs_present() || len > (int) sizeof tmp) return -1;
    memset(&f, 0, sizeof f);
    if (lfs_file_open(&lfs, &f, name, LFS_O_RDONLY) < 0) return -1;
    int ok = lfs_file_size(&lfs, &f) == len && lfs_file_read(&lfs, &f, tmp, len) == len;
    lfs_file_close(&lfs, &f);
    if (!ok) return -1;
    memcpy(dst, tmp, len);
    return 0;
}

int echofi_storage_web_allowed(const char *path, int write)
{
    size_t n = strcspn(path, "?");
    static const char *const files[] = {ECHOFI_NAMES_FILE, ECHOFI_CERT_FILE, ECHOFI_KEY_FILE};
    for (int i = 0; i < (write ? 3 : 1); i++)
        if (strlen(files[i]) == n && !memcmp(path, files[i], n)) return 1;
    return 0;
}
