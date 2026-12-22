#include "status_led.h"

#include <stdbool.h>

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_ECHOFI_STATUS_LED_GPIO >= 0

#define LED_GPIO CONFIG_ECHOFI_STATUS_LED_GPIO
#ifdef CONFIG_ECHOFI_STATUS_LED_ACTIVE_LOW
#define LED_ON   0
#else
#define LED_ON   1
#endif

static volatile bool s_run;
static volatile bool s_done = true;

static void blink_task(void *arg)
{
    bool on = false;
    while (s_run) {
        on = !on;
        gpio_set_level(LED_GPIO, on ? LED_ON : !LED_ON);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    gpio_set_level(LED_GPIO, !LED_ON);
    s_done = true;
    vTaskDelete(NULL);
}

void status_led_blink_start(void)
{
    if (s_run) return;
    gpio_reset_pin(LED_GPIO);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(LED_GPIO, !LED_ON);
    s_run = true;
    s_done = false;
    xTaskCreate(blink_task, "led", 2048, NULL, 2, NULL);
}

void status_led_blink_stop(void)
{
    s_run = false;
    for (int i = 0; i < 20 && !s_done; i++) vTaskDelay(pdMS_TO_TICKS(50));
    gpio_reset_pin(LED_GPIO);
}

#else
void status_led_blink_start(void) {}
void status_led_blink_stop(void) {}
#endif
