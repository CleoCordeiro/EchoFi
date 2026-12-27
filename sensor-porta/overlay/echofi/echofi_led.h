/* Sensor LED, no I/O: one step every ECHOFI_LED_TICK_MS says whether it is lit (tested on the PC in
 * host/test_led.c).
 *   short press on the button: one blink, the moment it is pressed
 *   door opened or closed (magnet), including when it wakes the sensor: one short blink
 *   configuration mode (Bluetooth open): medium blinks, 0.5 s lit and 0.5 s off
 *   saving the configuration or connecting to Wi-Fi: one longer blink
 *   rest of the time: off */
#ifndef ECHOFI_LED_H
#define ECHOFI_LED_H

#define ECHOFI_LED_TICK_MS 100

typedef struct {
    int down;    /* button in the previous step */
    int tap;     /* steps left of the press blink */
    int confirm; /* steps left of the confirmation (the first ones stay off) */
    int phase;   /* position in the configuration mode blink */
    int door;    /* last steady door position + 1; 0 = not read yet */
    int door_raw; /* reading of the previous step + 1 */
} echofi_led_t;

void echofi_led_confirm(echofi_led_t *l);

/* A short blink now (the sensor woke up by the magnet or the button). */
void echofi_led_blink(echofi_led_t *l);

/* config: Bluetooth open; down: button pressed; door: 1 open, 0 closed, -1 no pin. Returns 1 = lit. */
int echofi_led_step(echofi_led_t *l, int config, int down, int door);

#endif
