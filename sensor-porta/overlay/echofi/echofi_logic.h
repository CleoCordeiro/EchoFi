/* Decisão do sensor, sem E/S: dado o motivo do despertar e o estado da
 * porta, diz o que fazer. Fica pura de propósito para testar no PC.
 *
 * Regra: porta aberta por 3 minutos SEGUIDOS (configurável) -> desliga o ar.
 * Fechar a porta cancela (o deep sleep seguinte troca o timer); abrir de novo
 * recomeça a contagem. Depois de desligar, não repete até a porta fechar e
 * abrir outra vez.
 *
 * Se o ar não responder, tenta de novo a cada retry_s, até max_tries vezes.
 * Enquanto a porta seguir aberta, depois disso o sensor acorda a cada
 * ECHOFI_RECHECK_S para conferir se ligaram o ar (uma tentativa por vez) e
 * desliga se estiver ligado. Fechar a porta encerra as conferências. */
#ifndef ECHOFI_LOGIC_H
#define ECHOFI_LOGIC_H

#include <stdint.h>

#define ECHOFI_RECHECK_S 600   /* conferência periódica com a porta aberta */
#define ECHOFI_RECHECK_CYCLE 6 /* a contagem volta a 1 depois disto (1 h) */

typedef enum {
    ECHOFI_WAKE_BOOT = 0,   /* energia/reset/pilha nova */
    ECHOFI_WAKE_MAGNET = 1, /* o ímã mudou de estado */
    ECHOFI_WAKE_TIMER = 2   /* o timer do deep sleep disparou */
} echofi_wake_t;

typedef enum {
    ECHOFI_ACT_SLEEP_MAGNET = 0, /* dorme esperando só o ímã (sem timer) */
    ECHOFI_ACT_SLEEP_TIMER = 1,  /* dorme com timer de sleep_s (e o ímã também acorda) */
    ECHOFI_ACT_TURN_OFF_AIR = 2  /* liga o Wi-Fi, lê o ar e desliga se estiver ligado */
} echofi_act_t;

typedef struct {
    uint32_t wait_s;    /* porta aberta por quanto tempo antes de desligar (180) */
    uint32_t retry_s;   /* espera entre tentativas se o ar não responder (60) */
    uint8_t max_tries;  /* tentativas no total (3) */
} echofi_cfg_t;

typedef struct {
    uint8_t tries;      /* tentativas já feitas nesta abertura; guardar na flash entre sonos */
    uint8_t recheck;    /* 0 = ainda não; 1..ECHOFI_RECHECK_CYCLE = nº da conferência marcada; idem */
} echofi_state_t;

typedef struct {
    echofi_act_t act;
    uint32_t sleep_s;   /* só para ACT_SLEEP_TIMER */
} echofi_decision_t;

void echofi_cfg_defaults(echofi_cfg_t *c);

/* door_open: 1 aberta, 0 fechada. Atualiza st. */
echofi_decision_t echofi_decide(const echofi_cfg_t *c, echofi_state_t *st,
                                echofi_wake_t wake, int door_open);

/* Depois de ACT_TURN_OFF_AIR: air_result 1 = desligou ou já estava
 * desligado, 0 = não conseguiu falar com o ar. */
echofi_decision_t echofi_after_air(const echofi_cfg_t *c, echofi_state_t *st,
                                   int air_result, int door_open);

#endif
