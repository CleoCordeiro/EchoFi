/* Placa: pinos, botão, ímã, pilhas e LED. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

static echofi_led_t g_led; /* a página e o Bluetooth pedem a piscada de confirmação */
static int g_pin = -1;     /* pino do ímã */
static int g_batt_mv = -1;

int ef_is_button(int role)
{
    return role == IOR_Button || role == IOR_Button_n || role == IOR_Button_pd || role == IOR_Button_pd_n;
}

extern bool BTN_ShouldInvert(int index); /* new_pins.c */

/* Botão com pino conhecido: 1 apertado, 0 solto. -1 = nenhum pino tem a função Button. */
int ef_button_pressed(void)
{
    int found = -1;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (ef_is_button(role)) {
            int v = HAL_PIN_ReadDigitalInput(i);
            if (BTN_ShouldInvert(i) ? v : !v) return 1;
            found = 0;
        }
    }
    return found;
}

void ef_door_pin_setup(void)
{
    static const int roles[] = {IOR_DoorSensorWithDeepSleep, IOR_DoorSensorWithDeepSleep_NoPup,
                                IOR_DoorSensorWithDeepSleep_pd};
    for (int k = 0; k < 3 && g_pin < 0; k++) {
        g_pin = PIN_FindPinIndexForRole(roles[k], -1);
        if (g_pin < 0) continue;
        if (k == 0) HAL_PIN_Setup_Input_Pullup(g_pin);
        else if (k == 1) HAL_PIN_Setup_Input(g_pin);
        else HAL_PIN_Setup_Input_Pulldown(g_pin);
    }
}

int ef_door_read(void)
{
    if (g_pin < 0) return -1;
    return (HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0) ^ ef_door_inv();
}

/* Pinos de fábrica: só preenche o que falta. Não troca pino escolhido pela página ou pelo
 * Bluetooth, nem toma um pino que já tem outra função. */
void ef_factory_pins(void)
{
#ifdef DOOR_PIN_FACTORY
    int door = 0, btn = 0, changed = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int r = PIN_GetPinRoleForPinIndex(i);
        door |= r == IOR_DoorSensorWithDeepSleep || r == IOR_DoorSensorWithDeepSleep_NoPup ||
                r == IOR_DoorSensorWithDeepSleep_pd;
        btn |= r == IOR_Button || r == IOR_Button_n || r == IOR_Button_pd || r == IOR_Button_pd_n;
    }
    if (!door && PIN_GetPinRoleForPinIndex(DOOR_PIN_FACTORY) == IOR_None) {
        PIN_SetPinRoleForPinIndex(DOOR_PIN_FACTORY, IOR_DoorSensorWithDeepSleep);
        changed = 1;
    }
    if (!btn && PIN_GetPinRoleForPinIndex(BTN_PIN_FACTORY) == IOR_None) {
        PIN_SetPinRoleForPinIndex(BTN_PIN_FACTORY, IOR_Button);
        changed = 1;
    }
    if (changed) CFG_Save_SetupTimer();
#endif
}

/* ---- pilhas ---- */
static int g_batt_raw = -1;

/* Liga o divisor só durante a leitura, para não gastar pilha. Chamada em EchoFi_Init, antes do Wi-Fi:
 * com o rádio ligado a tensão das pilhas cai e a leitura sai baixa. */
void ef_battery_read(void)
{
#ifdef BATT_EN_PIN
    if (PIN_GetPinRoleForPinIndex(BATT_EN_PIN) != IOR_None || PIN_GetPinRoleForPinIndex(BATT_ADC_PIN) != IOR_None ||
        g_pin == BATT_EN_PIN || g_pin == BATT_ADC_PIN) return;
    HAL_PIN_Setup_Output(BATT_EN_PIN);
    HAL_PIN_SetOutputValue(BATT_EN_PIN, 1);
    /* como o firmware original: espera o divisor assentar, até 5 leituras seguidas quase iguais
     * (11 contagens = 10 mV no pino). Sem assentar em 0,5 s, vale a última. */
    int raw = -1, prev = -1, sum = 0, same = 0;
    for (int i = 0; i < 25 && same < 5; i++) {
        rtos_delay_milliseconds(20);
        raw = HAL_ADC_Read(BATT_ADC_PIN);
        if (raw > 0 && prev > 0 && raw - prev <= 11 && prev - raw <= 11) {
            same++;
            sum += raw;
        } else {
            same = raw > 0;
            sum = same ? raw : 0;
        }
        prev = raw;
    }
    HAL_PIN_SetOutputValue(BATT_EN_PIN, 0);
    if (same == 5) raw = sum / 5;
    g_batt_raw = raw;
#endif
}

/* Converte a leitura feita antes do Wi-Fi. Só mede de novo (a cada BATT_EVERY_S) se ela falhou. */
void ef_battery_second(int sleeping)
{
#ifdef BATT_EN_PIN
    static int wait;
    if (sleeping || g_batt_mv >= 0) return;
    g_batt_mv = echofi_battery_mv(g_batt_raw, saradc_val.low, saradc_val.high);
    if (g_batt_mv >= 0 || --wait > 0) return;
    wait = BATT_EVERY_S;
    ef_battery_read();
#endif
}

#if ECHOFI_BLE
static const int DOOR_ROLES[] = {IOR_DoorSensorWithDeepSleep_NoPup, IOR_DoorSensorWithDeepSleep,
                                 IOR_DoorSensorWithDeepSleep_pd}; /* na ordem de echofi_pins_t.pull */

static int g_pull;            /* puxada atual dos pinos sem função: 0 = como o boot deixou, 1 cima, 2 baixo */

echofi_pins_t ef_pins_get(void)
{
    echofi_pins_t p = {-1, -1, 1};
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (p.btn < 0 && ef_is_button(role)) p.btn = i;
        for (int k = 0; k < 3; k++)
            if (p.door < 0 && role == DOOR_ROLES[k]) { p.door = i; p.pull = k; }
    }
    return p;
}

void ef_pins_apply(const echofi_pins_t *p)
{
    echofi_pins_t old = ef_pins_get();
    if (old.door == p->door && old.btn == p->btn && old.pull == p->pull) return;
    /* tira os papéis antigos (de todos os pinos) antes de pôr os novos: os dois podem trocar de lugar */
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i), door = 0;
        for (int k = 0; k < 3; k++) door |= role == DOOR_ROLES[k];
        if ((door && (i != p->door || role != DOOR_ROLES[p->pull])) || (ef_is_button(role) && i != p->btn))
            PIN_SetPinRoleForPinIndex(i, IOR_None);
    }
    if (p->door >= 0) PIN_SetPinRoleForPinIndex(p->door, DOOR_ROLES[p->pull]);
    if (p->btn >= 0 && p->btn != old.btn) PIN_SetPinRoleForPinIndex(p->btn, IOR_Button);
    CFG_Save_SetupTimer();
    g_pull = 0;
    g_pin = -1;
    ef_door_pin_setup();
}

/* Pinos sem função (os que o botão ou o ímã ainda não identificados podem usar). */
uint32_t ef_pins_free(void)
{
    uint32_t m = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++)
        if (((EF_PIN_MASK >> i) & 1) && PIN_GetPinRoleForPinIndex(i) == IOR_None) m |= 1u << i;
#ifdef LED_PIN
    m &= ~(1u << LED_PIN); /* o LED não é botão nem ímã */
#endif
    return m;
}

void ef_pins_pull(int pull)
{
    if (g_pull == pull) return;
    uint32_t m = ef_pins_free();
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        if (!((m >> i) & 1)) continue;
        if (pull == 2) HAL_PIN_Setup_Input_Pulldown(i);
        else HAL_PIN_Setup_Input_Pullup(i);
    }
    g_pull = pull;
    rtos_delay_milliseconds(10);
}

uint32_t ef_pins_level(void)
{
    uint32_t level = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++)
        if (((EF_PIN_MASK >> i) & 1) && HAL_PIN_ReadDigitalInput(i)) level |= 1u << i;
    return level;
}
#endif

/* LED azul do sensor de porta (acende em nível 0). Quando acende: ver echofi_led.h. No sono o
 * pino fica solto, o que também não acende. Não mexe se o pino for o do botão ou o do ímã.
 * Um timer de 100 ms: o passo de 1 s perderia um toque curto e não faria as piscadas. */
static beken_timer_t g_led_timer;

static void led_tick(void *arg)
{
    (void) arg;
#ifdef LED_PIN
    if (g_pin == LED_PIN || PIN_GetPinRoleForPinIndex(LED_PIN) == IOR_Button) return;
    if (PIN_GetPinRoleForPinIndex(LED_PIN) != IOR_None) PIN_SetPinRoleForPinIndex(LED_PIN, IOR_None);
    int config = 0;
#if ECHOFI_BLE
    config = EchoFiBle_Active();
#endif
    int on = echofi_led_step(&g_led, config, ef_button_pressed() == 1, ef_door_read());
    HAL_PIN_Setup_Output(LED_PIN);
    HAL_PIN_SetOutputValue(LED_PIN, !on);
#endif
}

void ef_led_init(void)
{
    /* 3 = acordou por um pino (ímã ou botão): a mudança já aconteceu, não há como vê-la nas leituras */
    if (g_rebootReason == 3) echofi_led_blink(&g_led);
    led_tick(NULL);
    if (rtos_init_timer(&g_led_timer, ECHOFI_LED_TICK_MS, led_tick, NULL) == kNoErr) rtos_start_timer(&g_led_timer);
}

/* Depois de ligar ou de salvar (nunca ao acordar do sono): uma piscada quando o Wi-Fi conectar. */
void ef_led_wifi_second(void)
{
    static int done;
    if (done || !Main_HasWiFiConnected()) return;
    done = 1;
    if (g_rebootReason == 0 || g_rebootReason == 1) echofi_led_confirm(&g_led);
}

int ef_door_pin(void) { return g_pin; }
int ef_door_level(void) { return HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0; }
int ef_battery_mv(void) { return g_batt_mv; }
void ef_led_confirm(void) { echofi_led_confirm(&g_led); }

#endif
