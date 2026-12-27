/* Ajustes em uso (gravados no LittleFS), arquivos pequenos e certificado do ar. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "../../littlefs/our_lfs.h"
#include "echofi_cred.h" /* gerado pelo build.sh; vazio sem ECHOFI_CERT_DIR */

static echofi_settings_t g_set; /* trocado só por ef_settings_update; fora da tarefa de 1 s, ler com ef_settings_get */
static SemaphoreHandle_t g_set_lock;

static void settings_load(void)
{
    echofi_settings_defaults(&g_set);
    byte *j = LFS_ReadFile(EF_CONFIG_FILE);
    if (j) {
        if (echofi_settings_from_json(&g_set, (const char *) j) != 0) echofi_settings_defaults(&g_set);
        free(j);
    }
}

/* Firmware anterior (cache de 16 B) deixava cada um destes num bloco de 4 KB. Regravar libera o bloco. */
void ef_shrink_file(const char *name)
{
    struct lfs_info info;
    if (!lfs_present() || lfs_stat(&lfs, name, &info) < 0 || info.size <= 16 || info.size > 512) return;
    byte *b = LFS_ReadFile(name);
    if (!b) return;
    if (echofi_storage_write(name, b, (int) info.size) != 0) ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não regravou %s", name);
    free(b);
}

echofi_settings_t ef_settings_get(void)
{
    xSemaphoreTake(g_set_lock, portMAX_DELAY);
    echofi_settings_t s = g_set;
    xSemaphoreGive(g_set_lock);
    return s;
}

/* Muda uma cópia, grava e só depois troca os ajustes em uso, sem outra tarefa no meio. */
int ef_settings_update(ef_settings_edit_t edit, const void *ctx)
{
    xSemaphoreTake(g_set_lock, portMAX_DELAY);
    echofi_settings_t s = g_set;
    int r = EF_SETTINGS_EINVAL;
    if (edit(&s, ctx) == 0) {
        char j[200];
        int n = echofi_settings_to_json(&s, j, sizeof j);
        r = EF_SETTINGS_EWRITE;
        if (n > 0 && echofi_storage_write(EF_CONFIG_FILE, j, n) == 0) {
            g_set = s;
            r = EF_SETTINGS_OK;
        }
    }
    xSemaphoreGive(g_set_lock);
    return r;
}

int ef_edit_json(echofi_settings_t *s, const void *json) { return echofi_settings_from_json(s, json); }
int ef_edit_remote(echofi_settings_t *s, const void *json) { return echofi_settings_from_remote(s, json); }

int ef_file_exists(const char *name)
{
    byte *b = LFS_ReadFile(name);
    if (!b) return 0;
    free(b);
    return 1;
}

/* Certificado e chave do ar. O arquivo no LittleFS (página ou Bluetooth) vale mais que a cópia
 * embutida, que fica só na memória do programa: não é copiada para o LittleFS. */
static byte *cred_read(const char *name, const char *built_in)
{
    byte *b = LFS_ReadFile(name);
    if (b || !built_in[0]) return b;
    size_t n = strlen(built_in) + 1;
    b = malloc(n);
    if (b) memcpy(b, built_in, n);
    return b;
}

static int cred_has(const char *name, const char *built_in)
{
    return built_in[0] || ef_file_exists(name);
}

void ef_store_init(void)
{
    g_set_lock = xSemaphoreCreateMutex();
    settings_load();
}

int ef_door_inv(void) { return g_set.door_inv; }

byte *ef_cert_read(void) { return cred_read(ECHOFI_CERT_FILE, echofi_cred_pem); }
byte *ef_key_read(void) { return cred_read(ECHOFI_KEY_FILE, echofi_cred_key); }
int ef_cert_present(void) { return cred_has(ECHOFI_CERT_FILE, echofi_cred_pem); }
int ef_key_present(void) { return cred_has(ECHOFI_KEY_FILE, echofi_cred_key); }

#endif
