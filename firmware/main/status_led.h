/* LED da placa piscando enquanto o modo de configuração está no ar. */
#pragma once

/* Começa a piscar (tarefa própria). Sem efeito se ECHOFI_STATUS_LED_GPIO < 0. */
void status_led_blink_start(void);

/* Para e apaga o LED. */
void status_led_blink_stop(void);
