/* Board: pins, button, magnet, batteries and LED. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

static echofi_led_t g_led; /* the page and Bluetooth request the confirmation blink */
static int g_pin = -1; /* magnet pin */
static int g_batt_mv = -1;

int ef_is_button(int role)
{
    return role == IOR_Button || role == IOR_Button_n || role == IOR_Button_pd || role == IOR_Button_pd_n;
}

extern bool BTN_ShouldInvert(int index); /* new_pins.c */

/* Button with a known pin: 1 pressed, 0 released. -1 = no pin has the Button role. */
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

/* Roles of the magnet pin, in the order of echofi_pins_t.pull. */
enum { DOOR_NO_PULL, DOOR_PULL_UP, DOOR_PULL_DOWN, DOOR_ROLE_COUNT };
static const int DOOR_ROLES[DOOR_ROLE_COUNT] = {IOR_DoorSensorWithDeepSleep_NoPup, IOR_DoorSensorWithDeepSleep,
                                                IOR_DoorSensorWithDeepSleep_pd};

/* Index in DOOR_ROLES, or -1. */
static int door_role(int role)
{
    for (int k = 0; k < DOOR_ROLE_COUNT; k++)
        if (role == DOOR_ROLES[k]) return k;
    return -1;
}

void ef_door_pin_setup(void)
{
    static const int order[] = {DOOR_PULL_UP, DOOR_NO_PULL, DOOR_PULL_DOWN}; /* preference */
    for (int k = 0; k < DOOR_ROLE_COUNT && g_pin < 0; k++) {
        g_pin = PIN_FindPinIndexForRole(DOOR_ROLES[order[k]], -1);
        if (g_pin < 0) continue;
        if (order[k] == DOOR_PULL_UP) HAL_PIN_Setup_Input_Pullup(g_pin);
        else if (order[k] == DOOR_NO_PULL) HAL_PIN_Setup_Input(g_pin);
        else HAL_PIN_Setup_Input_Pulldown(g_pin);
    }
}

int ef_door_read(void)
{
    if (g_pin < 0) return -1;
    return (HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0) ^ ef_door_inv();
}

/* Factory pins: only fills in what is missing. Doesn't replace a pin chosen through the page or
 * Bluetooth, nor take a pin that already has another role. */
void ef_factory_pins(void)
{
#ifdef DOOR_PIN_FACTORY
    int door = 0, btn = 0, changed = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int r = PIN_GetPinRoleForPinIndex(i);
        door |= door_role(r) >= 0;
        btn |= ef_is_button(r);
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

/* ---- batteries ---- */
static int g_batt_raw = -1;

/* Connects the divider only during the reading, to save battery. Called in EchoFi_Init, before
 * Wi-Fi: with the radio on, the battery voltage drops and the reading comes out low. */
void ef_battery_read(void)
{
#ifdef BATT_EN_PIN
    if (PIN_GetPinRoleForPinIndex(BATT_EN_PIN) != IOR_None || PIN_GetPinRoleForPinIndex(BATT_ADC_PIN) != IOR_None ||
        g_pin == BATT_EN_PIN || g_pin == BATT_ADC_PIN)
        return;
    HAL_PIN_Setup_Output(BATT_EN_PIN);
    HAL_PIN_SetOutputValue(BATT_EN_PIN, 1);
    /* like the original firmware: wait for the divider to settle, up to 5 nearly equal readings in
     * a row (11 counts = 10 mV on the pin). If it hasn't settled in 0.5 s, the last one applies. */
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

/* Converts the reading taken before Wi-Fi. Only measures again (every BATT_EVERY_S) if it failed. */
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
enum { PULL_BOOT, PULL_UP, PULL_DOWN }; /* current pull of the pins with no role */
static int g_pull = PULL_BOOT;

echofi_pins_t ef_pins_get(void)
{
    echofi_pins_t p = {-1, -1, 1};
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if (p.btn < 0 && ef_is_button(role)) p.btn = i;
        int k = door_role(role);
        if (p.door < 0 && k >= 0) {
            p.door = i;
            p.pull = k;
        }
    }
    return p;
}

void ef_pins_apply(const echofi_pins_t *p)
{
    echofi_pins_t old = ef_pins_get();
    if (old.door == p->door && old.btn == p->btn && old.pull == p->pull) return;
    /* remove the old roles (from all pins) before setting the new ones: the two may swap places */
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        int role = PIN_GetPinRoleForPinIndex(i);
        if ((door_role(role) >= 0 && (i != p->door || role != DOOR_ROLES[p->pull])) ||
            (ef_is_button(role) && i != p->btn))
            PIN_SetPinRoleForPinIndex(i, IOR_None);
    }
    if (p->door >= 0) PIN_SetPinRoleForPinIndex(p->door, DOOR_ROLES[p->pull]);
    if (p->btn >= 0 && p->btn != old.btn) PIN_SetPinRoleForPinIndex(p->btn, IOR_Button);
    CFG_Save_SetupTimer();
    g_pull = PULL_BOOT;
    g_pin = -1;
    ef_door_pin_setup();
}

/* Pins with no role (the ones a not yet identified button or magnet may be using). */
uint32_t ef_pins_free(void)
{
    uint32_t m = 0;
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++)
        if (((EF_PIN_MASK >> i) & 1) && PIN_GetPinRoleForPinIndex(i) == IOR_None) m |= 1u << i;
#ifdef LED_PIN
    m &= ~(1u << LED_PIN); /* the LED is neither a button nor a magnet */
#endif
    return m;
}

void ef_pins_pull(int pull)
{
    if (g_pull == pull) return;
    uint32_t m = ef_pins_free();
    for (int i = 0; i < PLATFORM_GPIO_MAX; i++) {
        if (!((m >> i) & 1)) continue;
        if (pull == PULL_DOWN) HAL_PIN_Setup_Input_Pulldown(i);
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

/* Blue LED of the door sensor (lit at level 0). When it lights up: see echofi_led.h. During sleep
 * the pin floats, which doesn't light it either. Leaves it alone if the pin is the button's or the
 * magnet's. A 100 ms timer: the 1 s step would miss a short press and wouldn't do the blinks. */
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
    /* woken by a pin (magnet or button): the change already happened, the readings can't show it */
    if (g_rebootReason == ECHOFI_REASON_PIN) echofi_led_blink(&g_led);
    led_tick(NULL);
    if (rtos_init_timer(&g_led_timer, ECHOFI_LED_TICK_MS, led_tick, NULL) == kNoErr) rtos_start_timer(&g_led_timer);
}

/* After power-on or saving (never when waking from sleep): one blink when Wi-Fi connects. */
void ef_led_wifi_second(void)
{
    static int done;
    if (done || !Main_HasWiFiConnected()) return;
    done = 1;
    if (g_rebootReason == ECHOFI_REASON_POWER_ON || g_rebootReason == ECHOFI_REASON_RESTART) echofi_led_confirm(&g_led);
}

int ef_door_pin(void) { return g_pin; }
int ef_door_level(void) { return HAL_PIN_ReadDigitalInput(g_pin) ? 1 : 0; }
int ef_battery_mv(void) { return g_batt_mv; }
void ef_led_confirm(void) { echofi_led_confirm(&g_led); }

#endif
