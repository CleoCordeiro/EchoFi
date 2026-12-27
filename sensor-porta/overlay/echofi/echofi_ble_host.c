/* Bluetooth LE de configuração: o que o driver entrega ao protocolo (echofi_ble_proto.c). */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI && ECHOFI_BLE

#include "../../littlefs/our_lfs.h"

extern int bk_rand(void);

#define BLE_NEXT_FILE "echofi_ble_next" /* o botão pediu o Bluetooth: abrir no próximo boot */
#define BLE_PASS_FILE "echofi_ble_pass" /* senha do Bluetooth; sem o arquivo vale a de fábrica */
static char g_wifi_ssid[33], g_wifi_pass[64]; /* guardado até o SAVE */
static int g_wifi_staged;
static int g_held_pin = -1;   /* pino sem função que a pessoa segurou para abrir o Bluetooth */
static int g_btn_busy; /* botão apertado, ou reinício pedido por ele: não dormir */

/* Níveis de todos os pinos: o app compara leituras enquanto a pessoa mexe no ímã ou no botão.
 * Os pinos sem função viram entrada com a puxada pedida (o reinício desfaz). */
static int ble_pins(void *ctx, int pull, char *out, size_t max)
{
    (void) ctx;
    ef_pins_pull(pull);
    uint32_t level = ef_pins_level();
    int n = snprintf(out, max, "{\"ok\":true,\"mask\":%u,\"level\":%u,\"pull\":%d}", (unsigned) EF_PIN_MASK, (unsigned) level, pull);
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int ble_get_state(void *ctx, char *out, size_t max)
{
    (void) ctx;
    char cfgj[200], ssid[72], test[81];
    echofi_pins_t pins = ef_pins_get();
    echofi_settings_t set = ef_settings_get();
    echofi_settings_to_json(&set, cfgj, sizeof cfgj);
    snprintf(test, sizeof test, "%s", ef_air_test_text());
    echofi_utf8_trim(test);
    efb_json_escape(ssid, sizeof ssid, CFG_GetWiFiSSID());
    int n = 0;
    for (int short_ = 0; short_ < 2; short_++) { /* não coube: vai sem o texto do teste */
    n = snprintf(out, max,
                     "{\"ok\":true,\"wifi\":{\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ok\":%s,\"staged\":%s},\"cfg\":%s,"
                     "\"pins\":{\"door\":%d,\"btn\":%d,\"pull\":%d,\"level\":%d},"
                     "\"cert\":{\"pem\":%s,\"key\":%s},\"test\":{\"state\":\"%s\",\"text\":\"%s\"},\"pass_default\":%s,\"heap\":%u,\"left\":%u,"
                     "\"battery_mv\":%d,\"battery_pct\":%d,\"cloud_id\":\"%s\",\"owner\":%s}",
                     ssid, HAL_GetMyIPString(), HAL_GetWifiStrength(), Main_HasWiFiConnected() ? "true" : "false",
                     g_wifi_staged ? "true" : "false", cfgj, pins.door, pins.btn, pins.pull,
                     ef_door_pin() < 0 ? -1 : ef_door_level(), ef_cert_present() ? "true" : "false",
                     ef_key_present() ? "true" : "false",
                     ef_air_test_state(), short_ ? "" : test,
                     ef_file_exists(BLE_PASS_FILE) ? "false" : "true", (unsigned) xPortGetFreeHeapSize(), EchoFiBle_SecondsLeft(),
                     ef_battery_mv(), echofi_battery_pct(ef_battery_mv()),
                     ef_cloud_uid(), ef_cloud_owner()[0] ? "true" : "false");
    if (n >= 0 && (size_t) n < max) break;
    }
    return (n < 0 || (size_t) n >= max) ? -1 : n;
}

static int ble_get_pass(void *ctx, char *out, size_t max)
{
    (void) ctx;
    byte *b = LFS_ReadFile(BLE_PASS_FILE);
    if (!b) return 0;
    size_t n = strnlen((const char *) b, max - 1);
    memcpy(out, b, n);
    out[n] = 0;
    memset(b, 0, n);
    free(b);
    return (int) n;
}

static int ble_set_pass(void *ctx, const char *pass)
{
    (void) ctx;
    return echofi_storage_write(BLE_PASS_FILE, pass, (int) strlen(pass));
}

static void ble_random(void *ctx, uint8_t *out, size_t n)
{
    (void) ctx;
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t) (bk_rand() >> 3);
}

static int ble_set_wifi(void *ctx, const char *ssid, const char *pass)
{
    (void) ctx;
    snprintf(g_wifi_ssid, sizeof g_wifi_ssid, "%s", ssid);
    snprintf(g_wifi_pass, sizeof g_wifi_pass, "%s", pass);
    g_wifi_staged = 1;
    return 0;
}

static int ble_set_cfg(void *ctx, const char *json)
{
    (void) ctx;
    echofi_pins_t pins = ef_pins_get();
    char owner[ECHOFI_UID_MAX];
    int has = echofi_owner_from_json(json, owner);
    if (has < 0 || echofi_pins_from_json(&pins, json, EF_PIN_MASK) != 0) return -1; /* confere tudo antes de mudar algo */
    /* o app não achou o botão, mas ele foi usado para abrir esta sessão */
    if (pins.btn < 0 && pins.door >= 0 && pins.door != g_held_pin) pins.btn = g_held_pin;
    if (ef_settings_update(ef_edit_json, json) != EF_SETTINGS_OK) return -1;
    ef_pins_apply(&pins);
    return has ? ef_cloud_owner_set(owner) : 0;
}

static int ble_put_file(void *ctx, int slot, const uint8_t *data, size_t len)
{
    (void) ctx;
    init_lfs(1);
    if (!lfs_present()) return -1;
    lfs_mkdir(&lfs, "echofi"); /* já existir não é erro */
    return echofi_storage_write(slot == EFB_SLOT_PEM ? ECHOFI_CERT_FILE : ECHOFI_KEY_FILE, data, (int) len);
}

static int ble_scan(void *ctx, char *out, size_t max)
{
    (void) ctx;
    return ef_scan_json("{\"ok\":true,", out, max);
}

static int ble_test(void *ctx)
{
    (void) ctx;
    echofi_settings_t set = ef_settings_get();
    if (!set.ip[0] && !set.di[0]) return 2; /* escolha o ar antes */
    return ef_air_start_read(set.ip, set.port, set.di) == 0 ? 0 : 1;
}

static int ble_save(void *ctx)
{
    (void) ctx;
    if (g_wifi_staged) {
        CFG_SetWiFiSSID(g_wifi_ssid);
        CFG_SetWiFiPass(g_wifi_pass);
        HAL_DisableEnhancedFastConnect(); /* rede nova: sem atalho de canal/chave */
    }
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    ef_led_confirm();
    RESET_ScheduleModuleReset(2); /* salva e reinicia daqui a 2 s (a resposta sai antes) */
    return 0;
}

static void ble_exit(void *ctx)
{
    (void) ctx;
    memset(g_wifi_pass, 0, sizeof g_wifi_pass);
    g_wifi_staged = 0;
}

/* send, id, seconds_left e exit_ ficam por conta de echofi_ble.c (exit_ chama este antes) */
static const efb_host_t g_ble_host = {NULL, NULL, NULL, ble_get_state, ble_set_wifi, ble_set_cfg, ble_put_file,
                                      ble_scan, ble_test, ble_save, ble_exit, NULL,
                                      ble_get_pass, ble_set_pass, ble_random, ble_pins};

static void ble_start(void)
{
    int r = EchoFiBle_Start(&g_ble_host);
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: Bluetooth %s",
                r == 0 ? "ligado" : (r == 1 ? "já estava ligado" : "não ligou (memória, ou já houve uma sessão neste boot: reinicie)"));
}

/* Aperto longo. A pilha só abre uma vez por boot: se já abriu, deixa um recado e reinicia. */
static void ble_from_button(void)
{
    if (!EchoFiBle_Used()) { ble_start(); return; }
    byte one = 1;
    if (echofi_storage_write(BLE_NEXT_FILE, &one, 1) != 0) return;
    g_btn_busy = 2;
    RESET_ScheduleModuleReset(1);
}

/* Segurar o botão ECHOFI_HOLD_S segundos liga o Bluetooth. Sem pino conhecido, vale qualquer pino
 * sem função que saia do repouso por esse tempo (o ímã ainda não configurado também conta). */
void ef_ble_button_second(void)
{
    static echofi_hold_t hold;
    static int held;
    if (g_btn_busy == 2) return; /* reiniciando */
    g_btn_busy = 0;
    if (EchoFiBle_Active()) {
        memset(&hold, 0, sizeof hold);
        held = 0;
        return;
    }
    int down = ef_button_pressed();
    if (down >= 0) {
        static int stale = -1;
        down = echofi_hold_filter(&stale, g_rebootReason == 4, down);
        held = down ? held + 1 : 0;
        g_btn_busy = down && held <= ECHOFI_HOLD_S; /* preso não segura o sensor acordado */
        if (held == ECHOFI_HOLD_S) ble_from_button();
        return;
    }
    ef_pins_pull(1);
    uint32_t level = ef_pins_level();
    int pin = echofi_hold_step(&hold, ef_pins_free(), level);
    g_btn_busy = hold.pending;
    if (pin < 0) return;
    if (!((level >> pin) & 1)) { /* a função Button é "apertado = baixo" */
        g_held_pin = pin;
        echofi_pins_t p = ef_pins_get();
        if (p.door >= 0) { /* o ímã já é conhecido, então este é o botão */
            p.btn = pin;
            ef_pins_apply(&p);
        }
    }
    ble_from_button();
}

/* Abre o Bluetooth sozinho, uma vez por boot: ao pôr as pilhas ou depois de um reinício comum, só
 * se ainda falta configurar ou se o botão pediu. Sensor configurado abre apenas pelo botão.
 * Travamento e deep sleep (ímã, relógio) nunca abrem. Aos 8 s e não depois dos 30 s: se o Bluetooth
 * derrubar a placa, o OpenBeken conta boots curtos e, após alguns, sobe no modo de segurança. */
#define BLE_AUTO_S 8
void ef_ble_auto(void)
{
    static int s;
    if (s >= BLE_AUTO_S || ++s < BLE_AUTO_S) return;
    int missing = !CFG_GetWiFiSSID()[0] || !ef_settings_get().di[0] || ef_door_pin() < 0 || !ef_cert_present() ||
                  !ef_key_present();
    int asked = ef_file_exists(BLE_NEXT_FILE);
    if (asked) lfs_remove(&lfs, BLE_NEXT_FILE); /* vale para um boot só */
    if ((g_rebootReason == 0 || g_rebootReason == 1) && (missing || asked)) ble_start();
}

commandResult_t ef_cmd_ble(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "stop")) EchoFiBle_Stop();
    else if (Tokenizer_GetArgsCount() > 0 && !strcmp(Tokenizer_GetArg(0), "resetpass")) {
        init_lfs(1);
        lfs_remove(&lfs, BLE_PASS_FILE); /* volta à senha de fábrica */
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: senha do Bluetooth voltou à de fábrica");
    }
    else ble_start();
    return CMD_RES_OK;
}

int ef_ble_button_busy(void) { return g_btn_busy; }

#endif
