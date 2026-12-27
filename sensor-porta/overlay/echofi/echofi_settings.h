/* Configuração do sensor (guardada em /echofi/config.json no LittleFS).
 * Portátil e sem E/S: valida e converte de/para JSON. */
#ifndef ECHOFI_SETTINGS_H
#define ECHOFI_SETTINGS_H

#include <stddef.h>
#include <stdint.h>

#include "echofi_logic.h"

typedef struct {
    char di[37];       /* identificador do ar (vazio = nenhum escolhido) */
    char ip[16];       /* último IP conhecido (só uma dica; o di manda) */
    uint16_t port;     /* porta segura do ar (49154) */
    echofi_cfg_t rule; /* espera, intervalo, tentativas */
    uint8_t door_inv; /* 1 = pino em nível alto com a porta fechada */
} echofi_settings_t;

#define ECHOFI_WAIT_MIN_S 30
#define ECHOFI_WAIT_MAX_S 3600
#define ECHOFI_RETRY_MIN_S 10
#define ECHOFI_RETRY_MAX_S 600
#define ECHOFI_TRIES_MAX 10

void echofi_settings_defaults(echofi_settings_t *s);

/* 1 se os valores estão dentro dos limites e di/ip têm formato válido. */
int echofi_settings_valid(const echofi_settings_t *s);

/* Escreve o JSON (sempre com '\0'). Devolve o tamanho ou -1 se não couber. */
int echofi_settings_to_json(const echofi_settings_t *s, char *out, size_t max);

/* Lê o JSON sobre s (campos ausentes ficam como estão). Só aceita se o
 * resultado for válido; senão s não muda. 0 = ok, -1 = erro. */
int echofi_settings_from_json(echofi_settings_t *s, const char *json);

/* Ajustes vindos do Firebase (settings/<id>): só di, wait_s, retry_s e max_tries; o resto é
 * ignorado. Trocar de di esquece o endereço do anterior (o sensor procura o novo). 0 = ok,
 * -1 = inválido (s não muda). */
int echofi_settings_from_remote(echofi_settings_t *s, const char *json);

/* Pinos do ímã e do botão. Não ficam no arquivo do EchoFi: são funções de pino do OpenBeken. */
typedef struct {
    int door; /* -1 = nenhum */
    int btn;  /* -1 = nenhum */
    int pull; /* puxada interna do ímã: 0 = nenhuma, 1 = para cima, 2 = para baixo */
} echofi_pins_t;
#define ECHOFI_PIN_NONE 255 /* no JSON: "nenhum" */

/* Lê "door_pin", "btn_pin" e "door_pull" (todos opcionais) sobre p. `mask` diz quais pinos
 * existem e podem ser usados. 0 = ok, -1 = erro (p não muda). */
int echofi_pins_from_json(echofi_pins_t *p, const char *json, uint32_t mask);

/* Nome dado pelo dono ao ar `di`, lido de echofi/nomes.json ({"<di>":"<nome>"}). Devolve o tamanho em bytes;
 * 0 se não houver. Nunca corta um caractere UTF-8 ao meio. */
size_t echofi_name_from_json(const char *json, const char *di, char *out, size_t max);

#define ECHOFI_NAME_CHARS 24
#define ECHOFI_GENERIC_NAME "Ar-condicionado"

typedef struct { char di[37]; char ip[16]; uint16_t port; } echofi_found_t;

/* Resposta da busca: <head>"found":[{di,ip,port,name}]}. O nome vem de names_json (nomes.json; pode
 * ser NULL), com até ECHOFI_NAME_CHARS caracteres; sem nome, o genérico. Se o espaço não der, o nome
 * guardado vira o genérico antes de algum aparelho ficar de fora. Devolve o tamanho ou -1. */
int echofi_found_to_json(const echofi_found_t *f, int n, const char *names_json, const char *head,
                         char *out, size_t max);

/* Pilhas: mesma curva do firmware original (2400 mV = 0 %, 3000 mV = 100 %). -1 sem leitura. */
int echofi_battery_pct(int mv);

/* Tensão das pilhas em mV a partir da leitura do ADC (o P20 vê metade) e da calibração do chip
 * (leituras que correspondem a 1 V e 2 V no pino). -1 se a leitura ou a calibração não servem. */
int echofi_battery_mv(int raw, int cal_1v, int cal_2v);

#endif
