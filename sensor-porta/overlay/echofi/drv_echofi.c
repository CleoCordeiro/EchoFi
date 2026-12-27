/* Driver EchoFi: página de configuração (/echofi), leitura do ar e comandos.
 *   EchoFiHeap                  heap livre agora
 *   EchoFiAirRead <ip> [porta]  handshake DTLS + GET /oic/d + GET /power/vs/0 (só leitura)
 *   EchoFiBle [start|stop|resetpass]  Bluetooth LE de configuração (docs/ble-gatt.md); o botão
 *                               segurado por 5 s faz o mesmo que `EchoFiBle start`
 * Porta: lê o ímã, dorme entre eventos e desliga o ar pela regra de echofi_logic (porta ainda
 * aberta depois de wait_s). Inicia sozinho quando há um pino com papel DoorSensorWithDeepSleep;
 * sem esse pino, `startDriver EchoFi` só abre a página.
 * Certificado do ar: echofi/client.pem e echofi/client.key no LittleFS (a página envia pelo
 * /api/lfs/ do OpenBeken); sem eles, a cópia embutida na compilação local, se houver
 * (ECHOFI_CERT_DIR no build.sh).
 * De fábrica (BK7238): ímã no P22 com puxada para cima e botão no P14.
 * O único POST ao ar é o de desligar, em air_off_task.
 * Nuvem: com um dono configurado, cada abertura/fechamento e cada desligamento vão ao Firebase
 * (echofi_cloud.h, docs/firebase.md). Antes de desligar o ar, o sensor busca a automação mais
 * nova; sem resposta em ECHOFI_FETCH_MAX_S, age com a gravada. O resto da nuvem é secundário. */
#include "../../new_common.h"
#include "../../new_pins.h"
#include "../../new_cfg.h"
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "../../littlefs/our_lfs.h"

/* echofi_ota_hal.inc: há uma atualização sendo recebida */
extern int echofi_ota_active(void);

static size_t g_heap_min = (size_t) -1;

/* Para medir o gasto de pilha: quantas vezes acordou e quanto durou o ciclo anterior. Gravado uma
 * vez por ciclo, ao dormir (um ciclo que trava não entra). */
#define DIAG_FILE "echofi_diag"
static ef_diag_t g_diag;

/* Só os despertares pelo relógio (conferir o ar): quantos, quanto tempo acordado e no que deu. */
#define CHECKS_FILE "echofi_checks"
static ef_checks_t g_checks;

static void diag_load(void)
{
    echofi_storage_read_exact(DIAG_FILE, &g_diag, sizeof g_diag); /* de outro tamanho: começa do zero */
    g_diag.wakes++;
    echofi_storage_read_exact(CHECKS_FILE, &g_checks, sizeof g_checks);
}

void ef_heap_note(void)
{
    size_t h = xPortGetFreeHeapSize();
    if (h < g_heap_min) g_heap_min = h;
}

/* ---- porta: ímã, sono e desligar o ar ---- */
#define DOOR_FILE "echofi_state" /* echofi_saved_t: sobrevive ao deep sleep */
#define CONFIG_CHECK_S 10
static echofi_door_t g_door;
static echofi_saved_t g_saved;
static int g_sleeping;
static int g_sleep_level = -1; /* nível do ímã usado na decisão de dormir */
/* a porta mudou entre a decisão e o sono: o despertar de 1 s não é prazo vencido */
#define MOVED_FILE "echofi_moved"
static volatile int g_touched;
static int g_turned_off;        /* desligou de fato neste despertar */
static int g_recheck_wake;      /* nº da conferência periódica que acordou o sensor; 0 = não é uma */

static void door_save(void)
{
    echofi_saved_t s = echofi_door_saved(&g_door);
    if (s.tries == g_saved.tries && s.in_air == g_saved.in_air && s.recheck == g_saved.recheck) return;
    byte b[3] = {s.tries, s.in_air, s.recheck};
    if (echofi_storage_write(DOOR_FILE, b, 3) == 0) g_saved = s;
    else ADDLOG_ERROR(LOG_FEATURE_GENERAL, "Ecofy: não gravou %s", DOOR_FILE);
}

static void door_init(void)
{
    ef_factory_pins();
    ef_door_pin_setup();
    ef_cloud_load();
    ef_air_error_load();
    byte st[3] = {0, 0, 0}; /* o firmware anterior gravava 2 bytes */
    if (echofi_storage_read_exact(DOOR_FILE, st, 3) == 0 || echofi_storage_read_exact(DOOR_FILE, st, 2) == 0) {
        g_saved.tries = st[0];
        g_saved.in_air = st[1] <= 2 ? st[1] : 0;
        g_saved.recheck = st[2];
    }
    int moved = ef_file_exists(MOVED_FILE);
    if (moved) {
        lfs_remove(&lfs, MOVED_FILE);
        if (g_rebootReason == 4) g_rebootReason = 3; /* para todos, foi o ímã */
    }
    if (g_rebootReason == 4) g_recheck_wake = g_saved.recheck;
    echofi_wake_t wake = echofi_door_wake(g_rebootReason, moved);
    echofi_cfg_t rule = ef_settings_get().rule;
    /* energia ou reinício pedido: fica um tempo acordado para configurar; travamento, não */
    echofi_door_start(&g_door, &rule, &g_saved, wake, g_rebootReason == 0 || g_rebootReason == 1);
}

static void door_second(void)
{
    static int configured, check;
    if (g_sleeping) return;
    ef_air_save_new_address();
    int touched = g_touched;
    g_touched = 0;
    int result = ef_air_take_result();
    if (result != ECHOFI_AIR_NONE) {
        /* vai junto no próximo envio: só quando desligou de fato, ou falhou fora das
         * conferências periódicas (senão repetiria a cada 10 min) */
        int news = result == ECHOFI_AIR_OK ? (ef_air_sent() ? 1 : 0) : (ef_air_periodic() ? 0 : 2);
        if (result == ECHOFI_AIR_OK && ef_air_sent()) g_turned_off = 1;
        if (g_recheck_wake || g_rebootReason == 4) {
            g_checks.off += news == 1;
            g_checks.fail += result != ECHOFI_AIR_OK;
        }
        if (news) ef_cloud_report_off(news);
    }
    int raw = ef_door_read();
    int cloud_hold = ef_cloud_second(raw, g_door.open, g_recheck_wake > 1 && !g_turned_off);
    int fetched = ef_cloud_take_fetched();
    if (ef_cloud_take_reconfigure()) {
        configured = 0;
        check = 0;
    }
    if (touched || (!configured && --check <= 0)) {
        check = CONFIG_CHECK_S;
        configured = ef_settings_get().di[0] && ef_cert_present() && ef_key_present();
    }
    echofi_door_in_t in = {.open = raw, .configured = configured,
                           .can_send = Main_HasWiFiConnected() && !ef_air_busy(),
                           .keep_awake = ef_air_busy() || cloud_hold || OTA_GetProgress() != -1 || echofi_ota_active(),
                           .touched = touched, .air_result = result, .fetched = fetched};
#if ECHOFI_BLE
    if (EchoFiBle_Active() || ef_ble_button_busy()) in.keep_awake = 1;
#endif
    g_door.rule = ef_settings_get().rule;
    echofi_door_out_t out = echofi_door_second(&g_door, &in);
    if (g_door.open == 0) ef_cloud_fetch_cancel();
    door_save(); /* antes de falar com o ar ou dormir */
    if (out.what == ECHOFI_DO_FETCH) {
        ef_cloud_fetch_request();
    } else if (out.what == ECHOFI_DO_AIR_OFF) {
        ef_cloud_fetch_cancel();
        ef_air_start_off(g_door.st.recheck != 0);
    } else if (out.what == ECHOFI_DO_SLEEP) {
        g_sleeping = 1;
        g_sleep_level = ef_door_level();
        if ((g_sleep_level ^ ef_settings_get().door_inv) != g_door.open) g_sleep_level ^= 1; /* já mudou */
        /* dormir de propósito é um boot que deu certo; sem isto, 5 aberturas curtas da porta
         * (menos de 30 s acordado) poriam o OpenBeken em modo de segurança, sem driver nenhum */
        HAL_FlashVars_SaveBootComplete();
        g_diag.awake_s = ef_millis() / 1000;
        echofi_storage_write(DIAG_FILE, &g_diag, sizeof g_diag);
        if (g_rebootReason == 4) {
            uint32_t ms = ef_millis();
            g_checks.n++;
            g_checks.total_ms += ms;
            g_checks.last_ms = ms;
            if (ms > g_checks.max_ms) g_checks.max_ms = ms;
            echofi_storage_write(CHECKS_FILE, &g_checks, sizeof g_checks);
        }
        ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: dormindo (%u s; 0 = só o ímã)", (unsigned) out.sleep_s);
        g_pinDeepSleepWakeUp = out.sleep_s;
        g_bWantPinDeepSleep = true;
    }
}

/* Chamada pelo remendo em new_pins.c (mesma tarefa do driver), logo antes de dormir, com a borda
 * que acorda já escolhida. Se a porta mudou desde a decisão, o sensor esperaria a mudança errada:
 * dorme só 1 s, para acordar e reavaliar. */
unsigned EchoFi_SleepCheck(unsigned sleep_s)
{
    if (!g_sleeping || ef_door_pin() < 0 || ef_door_level() == g_sleep_level) return sleep_s;
    /* sem a marca, o despertar pareceria prazo vencido e desligaria o ar na hora */
    if (echofi_storage_write(MOVED_FILE, "1", 1) != 0) return sleep_s;
    return 1;
}

/* ---- comandos ---- */
static commandResult_t CMD_AirRead(const void *context, const char *cmd, const char *args, int flags)
{
    Tokenizer_TokenizeString(args, 0);
    if (Tokenizer_CheckArgsCountAndPrintWarning(cmd, 1)) return CMD_RES_NOT_ENOUGH_ARGUMENTS;
    int port = Tokenizer_GetArgsCount() > 1 ? Tokenizer_GetArgInteger(1) : 49154;
    return ef_air_start_read(Tokenizer_GetArg(0), port, "") == 0 ? CMD_RES_OK : CMD_RES_ERROR;
}

static commandResult_t CMD_Heap(const void *context, const char *cmd, const char *args, int flags)
{
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "Ecofy: heap livre %u (mínimo visto %u)", (unsigned) xPortGetFreeHeapSize(),
                (unsigned) g_heap_min);
    return CMD_RES_OK;
}

void EchoFi_Init(void)
{
    ef_store_init();
    if (g_rebootReason != 3 && g_rebootReason != 4) { /* não a cada despertar, para poupar a flash */
        ef_shrink_file(EF_CONFIG_FILE);
        ef_shrink_file(ECHOFI_NAMES_FILE);
    }
    door_init();
    diag_load();
    ef_battery_read(); /* depois de door_init, que diz qual pino é o do ímã */
    ef_led_init();
    CMD_RegisterCommand("EchoFiHeap", CMD_Heap, NULL);
    CMD_RegisterCommand("EchoFiAirRead", CMD_AirRead, NULL);
#if ECHOFI_BLE
    CMD_RegisterCommand("EchoFiBle", ef_cmd_ble, NULL);
#endif
    HTTP_RegisterCallback("/echofi", HTTP_ANY, echofi_http, 1);
}

void EchoFi_OnEverySecond(void)
{
    ef_heap_note();
#if ECHOFI_BLE
    if (!g_sleeping) {
        ef_ble_auto();
        ef_ble_button_second(); /* antes da porta: botão apertado segura o sono */
    }
#endif
    ef_led_wifi_second();
    ef_battery_second(g_sleeping);
    door_second();
}

size_t ef_heap_min(void) { return g_heap_min; }
const ef_diag_t *ef_diag(void) { return &g_diag; }
const ef_checks_t *ef_checks(void) { return &g_checks; }
const echofi_door_t *ef_door(void) { return &g_door; }
void ef_touch(void) { g_touched = 1; }

#endif
