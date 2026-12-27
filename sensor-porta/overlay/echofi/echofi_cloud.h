/* Envia o estado do sensor ao Firebase (formato em docs/firebase.md). Portátil: a rede entra
 * por funções (testado no PC em host/test_cloud.c). Uma conexão HTTPS por pedido. */
#ifndef ECHOFI_CLOUD_H
#define ECHOFI_CLOUD_H
#include <stddef.h>
#include <stdint.h>

#include "mbedtls/ssl.h"

#define ECHOFI_UID_MAX 129
#define ECHOFI_REFRESH_MAX 512
#define ECHOFI_TOKEN_MAX 1600

/* Identidade do sensor no Firebase Auth (conta anônima própria). O driver guarda na flash. */
typedef struct {
    char uid[ECHOFI_UID_MAX];
    char refresh[ECHOFI_REFRESH_MAX];
    char id_token[ECHOFI_TOKEN_MAX]; /* vale 1 h; o sensor não tem relógio, então tenta e renova no 401 */
} echofi_auth_t;

typedef struct {
    const char *owner; /* uid da conta do app que pode ler */
    const char *ip;    /* NULL ou "" = não mandar */
    int door;          /* 1 aberta, 0 fechada, -1 não mandar */
    int door_changed;  /* 1 = atualiza door_at */
    int battery_mv;    /* <0 = não mandar */
    int battery_pct;
    int air;           /* 0 nada, 1 desligou, 2 falhou */
    unsigned wakes;    /* despertares desde que há o registro (0 = não mandar os três) */
    unsigned awake_s;  /* segundos acordado no ciclo anterior */
    int reason;        /* motivo deste despertar: 0 ligou, 1 reinício, 3 pino, 4 relógio */
    uint32_t applied;  /* versão dos ajustes aplicados, ainda a confirmar no banco (0 = nada) */
    int fetch_only;    /* 1 = só lê os ajustes (antes de desligar o ar); os campos acima não vão */
} echofi_event_t;

typedef struct {
    void *ctx;
    int (*open)(void *ctx, const char *host); /* DNS + TCP na porta 443; 0 = ok */
    void (*close)(void *ctx);
    mbedtls_ssl_send_t *send;                 /* recebem ctx */
    mbedtls_ssl_recv_timeout_t *recv;
    uint32_t (*millis)(void);
    int (*stop)(void *ctx);                   /* 1 = desistir já (o ar tem prioridade) */
} echofi_net_t;

/* JSON do PATCH. Devolve o tamanho ou -1. */
int echofi_cloud_body(char *out, size_t max, const echofi_event_t *e);

#define ECHOFI_REMOTE_MAX 256

typedef struct {
    int auth_changed;                /* 1 = `a` mudou (guardar, mesmo se o envio falhar) */
    int reported;                    /* 1 = `applied` foi gravado */
    char remote[ECHOFI_REMOTE_MAX];  /* settings/<id> como veio; "" = sem resposta ou sem ajustes */
} echofi_cloud_res_t;

/* "version" dos ajustes: 1 a 4294967295; 0 = ausente ou inválida. */
uint32_t echofi_version_from_json(const char *json);

/* Valor de texto de "key" num JSON simples (sem escapes). 0 = ok. */
int echofi_json_str(const char *json, const char *key, char *out, size_t max);

/* "owner" num JSON de configuração: 1 = presente e válido (pode ser ""), 0 = ausente, -1 = inválido. */
int echofi_owner_from_json(const char *json, char out[ECHOFI_UID_MAX]);

/* Cria a conta ou renova o token se preciso, manda o evento e, na mesma conexão, confirma
 * `applied` e lê os ajustes. 0 = evento gravado (os dois extras podem falhar: ver res).
 * Com fetch_only, só lê os ajustes: 0 = lidos (res->remote vazio se não houver).
 * err: passo que falhou. */
int echofi_cloud_send(const echofi_net_t *net, echofi_auth_t *a, const echofi_event_t *e,
                      echofi_cloud_res_t *res, char *err, size_t err_max);

#endif
