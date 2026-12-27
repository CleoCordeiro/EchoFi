/* LED do sensor, sem E/S: um passo a cada ECHOFI_LED_TICK_MS diz se acende (testado no PC em
 * host/test_led.c).
 *   toque curto no botão: uma piscada, na hora em que aperta
 *   modo de configuração (Bluetooth aberto): piscadas médias, 0,5 s aceso e 0,5 s apagado
 *   salvar a configuração ou conectar no Wi-Fi: uma piscada mais longa
 *   resto do tempo: apagado */
#ifndef ECHOFI_LED_H
#define ECHOFI_LED_H

#define ECHOFI_LED_TICK_MS 100

typedef struct {
    int down;    /* botão no passo anterior */
    int tap;     /* passos que faltam da piscada do toque */
    int confirm; /* passos que faltam da confirmação (os primeiros ficam apagados) */
    int phase;   /* posição na piscada do modo de configuração */
} echofi_led_t;

void echofi_led_confirm(echofi_led_t *l);

/* config: Bluetooth aberto; down: botão apertado. Devolve 1 = aceso. */
int echofi_led_step(echofi_led_t *l, int config, int down);

#endif
