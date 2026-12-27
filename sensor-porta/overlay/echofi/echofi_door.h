/* Porta: junta a leitura do ímã com a regra de echofi_logic, um passo por segundo.
 * Não conhece pinos, Wi-Fi nem flash (testado no PC em host/test_door.c).
 * A contagem vale igual acordado ou dormindo: ao dormir, o timer leva o que falta. */
#ifndef ECHOFI_DOOR_H
#define ECHOFI_DOOR_H
#include <stdint.h>

#include "echofi_logic.h"

#define ECHOFI_BOOT_S 120    /* acordado depois de ligar */
#define ECHOFI_WINDOW_S 300  /* acordado depois de usar a página */
#define ECHOFI_WIFI_MAX_S 30 /* espera do Wi-Fi antes de contar como falha */
#define ECHOFI_AIR_MAX_S 120 /* tempo máximo do pedido ao ar */
#define ECHOFI_FETCH_MAX_S 15 /* espera pela automação do Firebase; depois vale a gravada */

/* O que sobrevive ao deep sleep (o driver grava na flash quando muda). */
typedef struct {
    uint8_t tries;
    uint8_t in_air; /* 1 = pedido ao ar em andamento; se reiniciar assim, conta como falha.
                     * 2 = buscando a automação; se reiniciar assim, desliga sem buscar */
    uint8_t recheck; /* echofi_state_t.recheck */
} echofi_saved_t;

typedef enum { ECHOFI_AIR_NONE = -1, ECHOFI_AIR_FAIL = 0, ECHOFI_AIR_OK = 1 } echofi_air_result_t;

typedef struct {
    int open;       /* leitura crua do pino: 1 aberta, 0 fechada, -1 sem pino */
    int configured; /* há di escolhido e certificado */
    int can_send;   /* Wi-Fi conectado e nenhuma outra conversa com o ar */
    int keep_awake; /* teste, atualização ou Bluetooth em andamento */
    int touched;    /* a página foi usada desde o último passo */
    int air_result; /* echofi_air_result_t */
    int fetched;    /* a busca pedida por DO_FETCH terminou, com ou sem sucesso */
} echofi_door_in_t;

/* DO_FETCH: venceu o tempo; buscar a automação mais nova antes de desligar o ar. */
typedef enum { ECHOFI_DO_NOTHING, ECHOFI_DO_SLEEP, ECHOFI_DO_AIR_OFF, ECHOFI_DO_FETCH } echofi_do_t;

typedef struct {
    echofi_do_t what;
    uint32_t sleep_s; /* DO_SLEEP: 0 = só o ímã ou o botão acorda */
} echofi_door_out_t;

typedef struct {
    echofi_cfg_t rule;
    echofi_state_t st;
    echofi_wake_t wake;
    int crashed;     /* reiniciou no meio de um pedido ao ar */
    int no_fetch;    /* reiniciou no meio de uma busca: neste boot não busca */
    int fetched;     /* já buscou para o desligamento em curso */
    int phase;
    int raw;         /* última leitura crua */
    int open;        /* leitura confirmada: 1, 0 ou -1 */
    uint32_t left;   /* WAIT: segundos que faltam (0 = nada marcado); WIFI/AIR: limite */
    uint32_t window; /* segundos que ainda fica acordado para configurar */
    uint32_t door_s; /* há quanto tempo está assim (estimado depois de dormir) */
    uint32_t counting; /* WAIT: o tempo da regra com que a contagem começou */
} echofi_door_t;

/* Motivo do despertar para a regra. reason = g_rebootReason (3 = pino, 4 = relógio). moved = a porta
 * mudou entre a decisão de dormir e o sono, e o sensor marcou 1 s no relógio só para reavaliar:
 * vale como mudança do ímã, nunca como prazo vencido. */
echofi_wake_t echofi_door_wake(int reason, int moved);

/* window: 1 = ligou ou reiniciou por pedido, fica acordado ECHOFI_BOOT_S. */
void echofi_door_start(echofi_door_t *d, const echofi_cfg_t *rule, const echofi_saved_t *saved,
                       echofi_wake_t wake, int window);

echofi_door_out_t echofi_door_second(echofi_door_t *d, const echofi_door_in_t *in);

/* Estado a guardar na flash. */
echofi_saved_t echofi_door_saved(const echofi_door_t *d);

#endif
