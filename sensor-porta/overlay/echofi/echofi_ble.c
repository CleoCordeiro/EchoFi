/* Bluetooth LE de configuração para o BK7238 (pilha BLE 5.2) e o BK7231N (BLE 5.x) do SDK.
 * Serviço GATT com duas características (RX: escrita, TX: notificação); o protocolo
 * está em echofi_ble_proto.c e documentado em docs/ble-gatt.md.
 *
 * Ciclo de vida: a pilha NÃO sobe sozinha no boot do SDK. EchoFiBle_Start() (alguns segundos
 * depois de ligar as pilhas, botão segurado 5 s, ou o comando EchoFiBle) chama ble_entry(), cria o banco GATT e começa a anunciar "EchoFi-XXXX".
 * Acaba por EXIT/SAVE do app, ou por ECHOFI_BLE_IDLE_S sem tráfego, ou por ECHOFI_BLE_MAX_S:
 * desconecta e para de anunciar. A pilha do SDK não tem como ser descarregada; a tarefa "ble"
 * dela fica parada (sem radio). Uma sessão por boot; para outra, reinicie (o deep sleep já reinicia).
 *
 * Os dois SDKs têm APIs diferentes: as partes próprias de cada um estão em #if PLATFORM_BK7238.
 *
 * ATENÇÃO: escrito a partir dos exemplos do próprio SDK, mas NÃO testado no aparelho. */
#include "../../new_common.h"
#include "../../logging/logging.h"
#include "../../hal/hal_wifi.h"

#include "echofi_ble.h"

#if ENABLE_DRIVER_ECHOFI && ECHOFI_BLE

#if PLATFORM_BK7238
#include "include.h"
#include "ble_api.h"

extern void ble_entry(void); /* build.sh tira a chamada que o SDK faz no boot */
#else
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
#endif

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
int EchoFiBle_Used(void) { return g_ever; }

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
#if PLATFORM_BK7238
#ifndef UNKNOW_ACT_IDX
#define UNKNOW_ACT_IDX 0xFF /* "nenhuma atividade livre"; só existe num cabeçalho interno do SDK */
#endif
static struct adv_param g_adv;
static uint8_t g_adv_idx = UNKNOW_ACT_IDX;
static volatile int g_adv_created;  /* a atividade existe na pilha: daqui em diante só reinicia */
static volatile int g_want_adv;     /* a tarefa EchoFiBle deve (re)começar a anunciar */
static volatile uint8_t g_conn_idx;

static void build_adv(void)
{
    memset(&g_adv, 0, sizeof g_adv);
    g_adv.channel_map = 7;
    g_adv.interval_min = 160; /* x0,625 ms = 100 ms */
    g_adv.interval_max = 160;
    g_adv.duration = 0;       /* sem prazo: quem para é a nossa tarefa */
    g_adv.prop = (1 << ADV_PROP_CONNECTABLE_POS) | (1 << ADV_PROP_SCANNABLE_POS);
    size_t nl = strlen(g_name);
    uint8_t *a = g_adv.advData; /* os flags quem põe é a pilha */
    a[0] = (uint8_t) (nl + 1); a[1] = 0x09; /* nome completo */
    memcpy(a + 2, g_name, nl);
    g_adv.advDataLen = (uint8_t) (2 + nl);
    uint8_t *r = g_adv.respData;
    r[0] = 17; r[1] = 0x07;     /* lista completa de UUIDs de 128 bits */
    memcpy(r + 2, UUID_SVC, 16);
    g_adv.respDataLen = 18;
}

static void on_adv_cmd(ble_cmd_t cmd, ble_cmd_param_t *param)
{
    (void) cmd;
    if (param->status == ERR_SUCCESS) g_adv_created = 1;
    else if (g_active) g_want_adv = 1;
}

/* Roda na tarefa EchoFiBle, nunca no callback da pilha. Se a pilha recusar, a tarefa repete. */
static void adv_tick(void)
{
    if (!g_want_adv || !g_adv_ready || g_connected) return;
    g_want_adv = 0; /* antes da chamada: on_adv_cmd pode pedir de novo */
    ble_err_t e;
    if (g_adv_created) {
        e = bk_ble_start_advertising(g_adv_idx, 0, on_adv_cmd); /* ao conectar, a pilha só parou o anúncio */
    } else {
        g_adv_idx = app_ble_get_idle_actv_idx_handle(ADV_ACTV);
        e = g_adv_idx == UNKNOW_ACT_IDX ? ERR_BLE_STATUS : bk_ble_adv_start(g_adv_idx, &g_adv, on_adv_cmd);
    }
    if (e != ERR_SUCCESS) g_want_adv = 1;
}

static void ble_radio_off(void)
{
    if (g_connected) bk_ble_disconnect(g_conn_idx);
    else if (g_adv_created) bk_ble_adv_stop(g_adv_idx, on_adv_cmd);
}
#else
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

static void ble_radio_off(void)
{
    uint8_t st = appm_get_app_status();
    if (st == APP_ST_CONNECTED) appm_disconnect(0x13);
    else if (st == APP_ST_ADVERTISING) appm_stop_advertising();
}
#endif

static void make_name(void)
{
    char mac[8] = {0};
    WiFI_GetMacAddress(mac);
    snprintf(g_id, sizeof g_id, "%02X%02X", (unsigned) (uint8_t) mac[4], (unsigned) (uint8_t) mac[5]);
    snprintf(g_name, sizeof g_name, "EchoFi-%s", g_id);
}

#if PLATFORM_BK7238
/* bits do descritor na pilha 5.2 (GATT) */
#define P_RD 0x0002
#define P_WC 0x0004
#define P_WR 0x0008
#define P_NTF 0x0010
#define P_UUID128 0x8000
#define X_NO_OFFSET 0x8000
#endif

static void create_db(void)
{
#if PLATFORM_BK7238
    static const bk_attm_desc_t d[6] = {
        {DECL_SERVICE, P_RD, 0},
        {DECL_CHAR, P_RD, 0},
        {{0}, P_WR | P_WC | P_UUID128, EFB_CHUNK | X_NO_OFFSET},
        {DECL_CHAR, P_RD, 0},
        {{0}, P_NTF | P_UUID128, EFB_CHUNK | X_NO_OFFSET},
        {DESC_CCC, P_RD | P_WR, 2 | X_NO_OFFSET},
    };
#else
    static const bk_attm_desc_t d[6] = {
        {DECL_SERVICE, BK_PERM_SET(RD, ENABLE), 0, 0},
        {DECL_CHAR, BK_PERM_SET(RD, ENABLE), 0, 0},
        {{0}, BK_PERM_SET(WRITE_REQ, ENABLE) | BK_PERM_SET(WRITE_COMMAND, ENABLE),
         BK_PERM_SET(RI, ENABLE) | BK_PERM_SET(UUID_LEN, UUID_128), EFB_CHUNK},
        {DECL_CHAR, BK_PERM_SET(RD, ENABLE), 0, 0},
        {{0}, BK_PERM_SET(NTF, ENABLE), BK_PERM_SET(RI, ENABLE) | BK_PERM_SET(UUID_LEN, UUID_128), EFB_CHUNK},
        {DESC_CCC, BK_PERM_SET(RD, ENABLE) | BK_PERM_SET(WRITE_REQ, ENABLE), 0, 0},
    };
#endif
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

#if PLATFORM_BK7238
static void on_read(read_req_t *r)
{
    uint16_t v = r->att_idx == IDX_CCC ? g_ntf : 0;
    app_gatts_rsp_t rsp;
    memset(&rsp, 0, sizeof rsp);
    rsp.con_idx = r->conn_idx;
    rsp.attr_handle = r->hdl;
    rsp.token = r->token;
    rsp.att_length = 2;
    rsp.value_length = 2;
    rsp.value = (uint8_t *) &v;
    rsp.status = 0;
    bk_ble_gatts_read_response(&rsp);
}

static void on_notice(ble_notice_t ev, void *param)
{
    switch (ev) {
    case BLE_5_STACK_OK:
        g_stack_up = 1;
        ble_appm_set_dev_name((uint8_t) strlen(g_name), (uint8_t *) g_name); /* a pilha zera o nome ao subir */
        create_db();
        break;
    case BLE_5_CREATE_DB:
        if (((create_db_t *) param)->status != ERR_SUCCESS) {
            ADDLOG_ERROR(LOG_FEATURE_GENERAL, "EchoFi: Bluetooth sem banco GATT (%d)", ((create_db_t *) param)->status);
            break;
        }
        g_adv_ready = 1;
        g_want_adv = g_active;
        break;
    case BLE_5_WRITE_EVENT:
        on_write((write_req_t *) param);
        break;
    case BLE_5_READ_EVENT:
        on_read((read_req_t *) param);
        break;
    case BLE_5_CONNECT_EVENT:
        g_conn_idx = ((conn_ind_t *) param)->conn_idx;
        g_connected = 1;
        g_last_rx_s = now_s();
        break;
    case BLE_5_DISCONNECT_EVENT:
        g_connected = 0;
        g_ntf = 0;
        g_tx_busy = 0;
        g_want_adv = g_active; /* o app pode tentar de novo */
        break;
    case BLE_5_TX_DONE:
        g_tx_busy = 0;
        break;
    default:
        break;
    }
}
#else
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
#endif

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
#if PLATFORM_BK7238
        if (tick % 25 == 0) adv_tick(); /* a cada 0,5 s */
#endif
        rtos_delay_milliseconds(20);
        if (++tick % 50 == 0 && EchoFiBle_SecondsLeft() == 0) break;
    }
    g_active = 0;
    rtos_delay_milliseconds(300); /* deixa a resposta do EXIT/SAVE sair */
    ble_radio_off();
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
#if PLATFORM_BK7238
    ble_set_notice_cb(on_notice);
#else
    ble_set_write_cb(on_write);
    ble_set_read_cb(on_read);
    ble_app_set_event_cb(on_event);
#endif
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
