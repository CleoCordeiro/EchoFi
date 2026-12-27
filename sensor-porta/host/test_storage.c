/* echofi_storage.c com o LittleFS do firmware numa flash de 8 blocos em memória (32 KB, como o
 * sensor, cache de 512). Regravar, faltar espaço e cair a energia no meio não perdem o antigo. */
#include <stdio.h>
#include <string.h>

#include "echofi_storage.h"
#include "lfs.h"

/* o lfs_util.h do OpenBeken registra os avisos por aqui */
void addLogAdv(int level, int feature, const char *fmt, ...)
{
    (void) level;
    (void) feature;
    (void) fmt;
}

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

#define BLOCK 4096
#define BLOCKS 8
static unsigned char disk[BLOCK * BLOCKS];
static int ops_left = -1; /* gravações/apagamentos até a "queda de energia"; -1 = sem queda */

static int dead(void)
{
    if (ops_left < 0) return 0;
    if (!ops_left) return 1;
    ops_left--;
    return 0;
}
static int bd_read(const struct lfs_config *c, lfs_block_t b, lfs_off_t o, void *p, lfs_size_t n)
{
    (void) c;
    memcpy(p, disk + b * BLOCK + o, n);
    return 0;
}
static int bd_prog(const struct lfs_config *c, lfs_block_t b, lfs_off_t o, const void *p, lfs_size_t n)
{
    (void) c;
    if (dead()) return LFS_ERR_IO;
    memcpy(disk + b * BLOCK + o, p, n);
    return 0;
}
static int bd_erase(const struct lfs_config *c, lfs_block_t b)
{
    (void) c;
    if (dead()) return LFS_ERR_IO;
    memset(disk + b * BLOCK, 0xff, BLOCK);
    return 0;
}
static int bd_sync(const struct lfs_config *c)
{
    (void) c;
    return 0;
}

#ifdef LFS_THREADSAFE /* o build.sh liga no lfs.h: toda chamada tem de soltar a trava que pegou */
static int locked;
static int bd_lock(const struct lfs_config *c)
{
    (void) c;
    CHECK(!locked);
    locked = 1;
    return 0;
}
static int bd_unlock(const struct lfs_config *c)
{
    (void) c;
    CHECK(locked);
    locked = 0;
    return 0;
}
#endif

static const struct lfs_config cfg = {.read = bd_read,
                                      .prog = bd_prog,
                                      .erase = bd_erase,
                                      .sync = bd_sync,
                                      .read_size = 1,
                                      .prog_size = 1,
                                      .block_size = BLOCK,
                                      .block_count = BLOCKS,
                                      .cache_size = 512,
                                      .lookahead_size = 16,
                                      .block_cycles = 500
#ifdef LFS_THREADSAFE
                                      ,
                                      .lock = bd_lock,
                                      .unlock = bd_unlock
#endif
};
lfs_t lfs;
static int mounted;
int lfs_present(void) { return mounted; }
void init_lfs(int create)
{
    (void) create;
    if (!mounted) mounted = lfs_mount(&lfs, &cfg) == 0;
}
static void reboot(void)
{
    ops_left = -1;
    if (mounted) lfs_unmount(&lfs);
    mounted = 0;
    init_lfs(0);
}

static int same(const char *name, const void *d, int len)
{
    static unsigned char got[8192];
    lfs_file_t f;
    if (lfs_file_open(&lfs, &f, name, LFS_O_RDONLY) < 0) return 0;
    int n = lfs_file_read(&lfs, &f, got, sizeof got);
    lfs_file_close(&lfs, &f);
    return n == len && !memcmp(got, d, len);
}

int main(void)
{
    static unsigned char pem[1300], key[1700], id[2200], neu[2200], big[20000];
    for (int i = 0; i < 2200; i++) {
        if (i < 1300) pem[i] = (unsigned char) i;
        if (i < 1700) key[i] = (unsigned char) (i * 3);
        id[i] = (unsigned char) (i * 5);
        neu[i] = (unsigned char) (i * 7 + 1);
    }
    memset(disk, 0xff, sizeof disk);
    CHECK(lfs_format(&lfs, &cfg) == 0);
    init_lfs(1);
    CHECK(lfs_mkdir(&lfs, "echofi") == 0);

    CHECK(echofi_storage_write(ECHOFI_CERT_FILE, pem, sizeof pem) == 0);
    CHECK(echofi_storage_write(ECHOFI_KEY_FILE, key, sizeof key) == 0);
    CHECK(echofi_storage_write("echofi_auth", id, sizeof id) == 0);
    for (int k = 0; k < 20; k++) {
        CHECK(echofi_storage_write(ECHOFI_CERT_FILE, pem, sizeof pem) == 0);
        CHECK(echofi_storage_write(ECHOFI_KEY_FILE, key, sizeof key) == 0);
        CHECK(echofi_storage_write("echofi_auth", id, sizeof id) == 0);
    }
    reboot();
    CHECK(same(ECHOFI_CERT_FILE, pem, sizeof pem) && same(ECHOFI_KEY_FILE, key, sizeof key) &&
          same("echofi_auth", id, sizeof id));

    /* não cabe: erro, e o antigo continua */
    CHECK(echofi_storage_write(ECHOFI_KEY_FILE, big, sizeof big + 0) != 0 || same(ECHOFI_KEY_FILE, big, sizeof big));
    reboot();
    CHECK(same(ECHOFI_CERT_FILE, pem, sizeof pem) && same("echofi_auth", id, sizeof id));
    CHECK(echofi_storage_write(ECHOFI_KEY_FILE, key, sizeof key) == 0);
    memset(big, 1, sizeof big);
    int full = 0;
    for (char n[8] = "e0"; !full && n[1] <= '9'; n[1]++) full = echofi_storage_write(n, big, 4000) != 0;
    CHECK(full);
    CHECK(echofi_storage_write(ECHOFI_KEY_FILE, big, 9000) != 0);
    reboot();
    CHECK(same(ECHOFI_KEY_FILE, key, sizeof key));
    for (char n[8] = "e0"; n[1] <= '9'; n[1]++) lfs_remove(&lfs, n);

    /* queda de energia em cada ponto da regravação: sobra o antigo ou o novo, inteiro */
    static unsigned char image[sizeof disk];
    reboot();
    memcpy(image, disk, sizeof disk);
    int done = 0;
    for (int at = 0; at < 4000 && !done; at++) {
        memcpy(disk, image, sizeof disk);
        reboot();
        ops_left = at;
        done = echofi_storage_write("echofi_auth", neu, sizeof neu) == 0;
        reboot();
        CHECK(same("echofi_auth", neu, sizeof neu) || (!done && same("echofi_auth", id, sizeof id)));
        CHECK(same(ECHOFI_KEY_FILE, key, sizeof key));
    }
    CHECK(done);

    /* registro de tamanho fixo */
    uint8_t rec[4] = {9, 9, 9, 9};
    CHECK(echofi_storage_write("r", "ab", 2) == 0);
    CHECK(echofi_storage_read_exact("r", rec, 3) != 0 && rec[0] == 9);
    CHECK(echofi_storage_read_exact("r", rec, 1) != 0 && rec[0] == 9);
    CHECK(echofi_storage_read_exact("nada", rec, 2) != 0 && rec[0] == 9);
    CHECK(echofi_storage_read_exact("r", rec, 2) == 0 && rec[0] == 'a' && rec[1] == 'b' && rec[2] == 9);

    /* rota /api/lfs/ */
    CHECK(echofi_storage_web_allowed("echofi/nomes.json", 0));
    CHECK(echofi_storage_web_allowed("echofi/nomes.json?x=1", 0));
    CHECK(echofi_storage_web_allowed("echofi/nomes.json", 1));
    CHECK(echofi_storage_web_allowed("echofi/client.pem", 1));
    CHECK(echofi_storage_web_allowed("echofi/client.key", 1));
    const char *closed[] = {"echofi/client.pem",
                            "echofi/client.key",
                            "echofi_auth",
                            "echofi_ble_pass",
                            "",
                            "echofi",
                            "echofi/",
                            "echofi/nomes.json/",
                            "echofi/nomes.jso",
                            "/echofi/nomes.json",
                            "echofi/../echofi_auth",
                            "echofi/nomes.json%00"};
    for (unsigned i = 0; i < sizeof closed / sizeof *closed; i++) CHECK(!echofi_storage_web_allowed(closed[i], 0));
    CHECK(!echofi_storage_web_allowed("echofi_auth", 1) && !echofi_storage_web_allowed("echofi_config.json", 1));

    printf(fails ? "%d falhas\n" : "test_storage: ok\n", fails);
    return fails != 0;
}
