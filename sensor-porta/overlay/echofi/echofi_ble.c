/* Bluetooth LE de configuração para o BK7231N (pilha BLE 5.x do SDK).
 * Serviço GATT com duas características (RX: escrita, TX: notificação); o protocolo
 * está em echofi_ble_proto.c e documentado em docs/ble-gatt.md.
 *
 * Ciclo de vida: o BLE NÃO sobe no boot. EchoFiBle_Start() (botão segurado 5 s, ou o comando
 * EchoFiBle) chama ble_entry(), cria o banco GATT e começa a anunciar "EchoFi-XXXX".
 * Acaba por EXIT/SAVE do app, ou por ECHOFI_BLE_IDLE_S sem tráfego, ou por ECHOFI_BLE_MAX_S:
 * desconecta e para de anunciar. A pilha do SDK não tem como ser descarregada; a tarefa "ble"
 * dela fica parada (sem radio). Uma sessão por boot; para outra, reinicie (o deep sleep já reinicia).
 *
 * ATENÇÃO: escrito a partir do adaptador Tuya do próprio SDK, mas NÃO testado no aparelho. */
#include "../../new_common.h"
#include "../../logging/logging.h"
#include "../../hal/hal_wifi.h"

#include "echofi_ble.h"

#if ENABLE_DRIVER_ECHOFI && ECHOFI_BLE

#include "ble_api.h"
#include "ble_pub.h"
#include "app_ble.h"
#include "app_ble_task.h"
#include "ble_ui.h"

extern void ble_app_set_event_cb(ble_event_cb_t func);
extern void ble_entry(void);
extern uint8_t appm_get_app_status(void);

#define APP_ST_ADVERTISING 3 /* valores do adaptador Tuya do SDK */
#define APP_ST_CONNECTED 9

/* UUIDs (iguais em docs/ble-gatt.md), do último byte para o primeiro:
 *   serviço e5c0f100-7b0e-4f6c-9a3d-0e6b3e8d1f00   RX ...f101   TX ...f102 */
static const uint8_t UUID_SVC[16] = {0x00, 0x1f, 0x8d, 0x3e, 0x6b, 0x0e, 0x3d, 0x9a, 0x6c, 0x4f, 0x0e, 0x7b, 0x00, 0xf1, 0xc0, 0xe5};
static const uint8_t UUID_RX[16] = {0x00, 0x1f, 0x8d, 0x3e, 0x6b, 0x0e, 0x3d, 0x9a, 0x6c, 0x4f, 0x0e, 0x7b, 0x01, 0xf1, 0xc0, 0xe5};
static const uint8_t UUID_TX[16] = {0x00, 0x1f, 0x8d, 0x3e, 0x6b, 0x0e, 0x3d, 0x9a, 0x6c, 0x4f, 0x0e, 0x7b, 0x02, 0xf1, 0xc0, 0xe5};

#define DECL_SERVICE {0x00, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DECL_CHAR {0x03, 0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define DESC_CCC {0x02, 0x29, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
#define IDX_RX 2
#define IDX_TX 4
#define IDX_CCC 5

static bk_attm_desc_t g_db[6];

static efb_t *g_p;
static efb_host_t g_host;
static volatile int g_active;       /* sessão em andamento */
static volatile int g_ever;         /* já iniciou neste boot */
static volatile int g_stack_up;     /* BLE_STACK_OK recebido */
static volatile int g_adv_ready;    /* banco GATT criado */
static volatile uint16_t g_ntf;     /* CCCD escrito pelo app */
static volatile int g_tx_busy;
static volatile int g_connected;
static volatile uint32_t g_last_rx_s, g_start_s;
static char g_id[5];
static char g_name[20];

static uint32_t now_s(void) { return (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS / 1000); }

const char *EchoFiBle_Id(void) { return g_id; }
int EchoFiBle_Active(void) { return g_active; }

unsigned EchoFiBle_SecondsLeft(void)
{
    if (!g_active) return 0;
    uint32_t n = now_s();
    uint32_t idle = ECHOFI_BLE_IDLE_S - (n - g_last_rx_s), cap = ECHOFI_BLE_MAX_S - (n - g_start_s);
    if ((int32_t) idle < 0) idle = 0;
    if ((int32_t) cap < 0) cap = 0;
    return idle < cap ? idle : cap;
}

/* ---- anúncio ---- */
static void build_adv(void)
{
    memset(&adv_info, 0, sizeof adv_info);
    adv_info.channel_map = 7;
    adv_info.interval_min = 160; /* x0,625 ms = 100 ms */
    adv_info.interval_max = 160;
    size_t nl = strlen(g_name);
    uint8_t *a = adv_info.advData;
    a[0] = 2; a[1] = 0x01; a[2] = 0x06;      /* flags: descobrível, sem BR/EDR */
    a[3] = (uint8_t) (nl + 1); a[4] = 0x09;  /* nome completo */
    memcpy(a + 5, g_name, nl);
    adv_info.advDataLen = (uint8_t) (5 + nl);
    uint8_t *r = adv_info.respData;
    r[0] = 17; r[1] = 0x07;                  /* lista completa de UUIDs de 128 bits */
    memcpy(r + 2, UUID_SVC, 16);
    adv_info.respDataLen = 18;
}

static void make_name(void)
{
    char mac[8] = {0};
    WiFI_GetMacAddress(mac);
    snprintf(g_id, sizeof g_id, "%02X%02X", (unsigned) (uint8_t) mac[4], (unsigned) (uint8_t) mac[5]);
    snprintf(g_name, sizeof g_name, "EchoFi-%s", g_id);
}

static void create_db(void)
{
    static const bk_attm_desc_t d[6] = {
        {DECL_SERVICE, BK_PERM_SET(RD, ENABLE), 0, 0},
        {DECL_CHAR, BK_PERM_SET(RD, ENABLE), 0, 0},
        {{0}, BK_PERM_SET(WRITE_REQ, ENABLE) | BK_PERM_SET(WRITE_COMMAND, ENABLE),
         BK_PERM_SET(RI, ENABLE) | BK_PERM_SET(UUID_LEN, UUID_128), EFB_CHUNK},
        {DECL_CHAR, BK_PERM_SET(RD, ENABLE), 0, 0},
        {{0}, BK_PERM_SET(NTF, ENABLE), BK_PERM_SET(RI, ENABLE) | BK_PERM_SET(UUID_LEN, UUID_128), EFB_CHUNK},
        {DESC_CCC, BK_PERM_SET(RD, ENABLE) | BK_PERM_SET(WRITE_REQ, ENABLE), 0, 0},
    };
    memcpy(g_db, d, sizeof g_db);
    memcpy(g_db[IDX_RX].uuid, UUID_RX, 16);
    memcpy(g_db[IDX_TX].uuid, UUID_TX, 16);
    struct bk_ble_db_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.att_db = g_db;
    cfg.att_db_nb = 6;
    cfg.prf_task_id = 0;
    cfg.start_hdl = 0;
    cfg.svc_perm = BK_PERM_SET(SVC_UUID_LEN, UUID_128);
    memcpy(cfg.uuid, UUID_SVC, 16);
    bk_ble_create_db(&cfg);
}

/* ---- callbacks da pilha (rodam na tarefa "ble": só copiam e marcam) ---- */
static void on_write(write_req_t *w)
{
    if (!g_active || !g_p) return;
    if (w->att_idx == IDX_CCC) {
        if (w->len >= 2) g_ntf = (uint16_t) (w->value[0] | (w->value[1] << 8));
        return;
    }
    g_last_rx_s = now_s();
    efb_rx(g_p, w->value, w->len);
}

static uint8_t on_read(read_req_t *r)
{
    if (r->att_idx == IDX_CCC) {
        uint16_t v = g_ntf;
        memcpy(r->value, &v, 2);
    }
    return 2;
}

static void on_event(ble_event_t ev, void *param)
{
    (void) param;
    switch (ev) {
    case BLE_STACK_OK:
        g_stack_up = 1;
        create_db();
        break;
    case BLE_CREATE_DB_OK:
        g_adv_ready = 1;
        if (g_active) appm_start_advertising();
        break;
    case BLE_CONNECT:
        g_connected = 1;
        g_last_rx_s = now_s();
        break;
    case BLE_DISCONNECT:
        g_connected = 0;
        g_ntf = 0;
        g_tx_busy = 0;
        if (g_active) appm_start_advertising(); /* o app pode tentar de novo */
        break;
    case BLE_TX_DONE:
        g_tx_busy = 0;
        break;
    default:
        break;
    }
}

/* ---- envio (chamado pela tarefa do protocolo) ---- */
static int h_send(void *ctx, const uint8_t *chunk, size_t len)
{
    (void) ctx;
    for (int i = 0; g_tx_busy && i < 500; i++) rtos_delay_milliseconds(2); /* espera o pedaço anterior sair */
    if (!g_active || !g_connected || !(g_ntf & 1)) return -1;
    g_tx_busy = 1;
    if (bk_ble_send_ntf_value((uint32_t) len, (uint8_t *) chunk, 0, IDX_TX) != ERR_SUCCESS) {
        g_tx_busy = 0;
        return -1;
    }
    return 0;
}

static unsigned h_left(void *ctx) { (void) ctx; return EchoFiBle_SecondsLeft(); }
static void (*g_app_exit)(void *);
static void h_exit(void *ctx)
{
    if (g_app_exit) g_app_exit(ctx);
    g_active = 0; /* a tarefa percebe e desliga */
}

/* ---- tarefa: processa quadros e vigia o tempo ---- */
static void ble_task(beken_thread_arg_t arg)
{
    (void) arg;
    uint32_t tick = 0;
    while (g_active) {
        efb_poll(g_p);
        rtos_delay_milliseconds(20);
        if (++tick % 50 == 0 && EchoFiBle_SecondsLeft() == 0) break;
    }
    g_active = 0;
    rtos_delay_milliseconds(300); /* deixa a resposta do EXIT/SAVE sair */
    uint8_t st = appm_get_app_status();
    if (st == APP_ST_CONNECTED) appm_disconnect(0x13);
    else if (st == APP_ST_ADVERTISING) appm_stop_advertising();
    rtos_delay_milliseconds(300);
    efb_t *p = g_p;
    g_p = NULL;
    rtos_delay_milliseconds(50);
    if (p) { efb_free(p); memset(p, 0, sizeof *p); free(p); } /* limpa a senha da RAM */
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: Bluetooth de configuração desligado");
    rtos_delete_thread(NULL);
}

int EchoFiBle_Start(const efb_host_t *app)
{
    if (g_active) return 1;
    if (g_ever) return -1;
    efb_t *p = malloc(sizeof *p);
    if (!p) return -1;
    g_host = *app;
    g_app_exit = app->exit_;
    g_host.id = (const char *(*)(void *)) EchoFiBle_Id;
    g_host.seconds_left = h_left;
    g_host.send = h_send;
    g_host.exit_ = h_exit;
    efb_init(p, &g_host);
    g_p = p;
    make_name();
    build_adv();
    ble_appm_set_dev_name((unsigned char) strlen(g_name), (unsigned char *) g_name);
    g_ntf = 0;
    g_tx_busy = 0;
    g_connected = 0;
    g_start_s = g_last_rx_s = now_s();
    g_active = 1;
    g_ever = 1;
    ble_set_write_cb(on_write);
    ble_set_read_cb(on_read);
    ble_app_set_event_cb(on_event);
    ble_entry();
    beken_thread_t th;
    if (rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, "EchoFiBle", (beken_thread_function_t) ble_task, 6144, 0) != kNoErr) {
        g_active = 0;
        g_p = NULL;
        free(p);
        return -1;
    }
    ADDLOG_INFO(LOG_FEATURE_GENERAL, "EchoFi: Bluetooth de configuração ligado (%s), %d s", g_name, ECHOFI_BLE_IDLE_S);
    return 0;
}

void EchoFiBle_Stop(void) { g_active = 0; }

#endif /* ENABLE_DRIVER_ECHOFI && ECHOFI_BLE */
