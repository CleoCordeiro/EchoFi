/* Configuração do usuário (Wi-Fi, IP do ar, tempos, volume), guardada na NVS
 * e editada pela página do modo de configuração (portal.c). Os valores
 * iniciais vêm do menuconfig/ambiente. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    char ssid[33];
    char pass[65];
    char air_ip[16];
    uint32_t interval_s;  /* entre verificações (padrão 600) */
    uint32_t recheck_s;   /* espera antes da 2ª foto (padrão 180) */
    uint8_t quiet_start_h; /* janela sem verificação [início, fim) */
    uint8_t quiet_end_h;
    uint8_t volume_pct;   /* 1..100 */
} echofi_config_t;

#define CONFIG_INTERVAL_MIN_S 60
#define CONFIG_INTERVAL_MAX_S (120 * 60)
#define CONFIG_RECHECK_MIN_S  30
#define CONFIG_RECHECK_MAX_S  (30 * 60)

/* --- regras puras (config_rules.c, testadas no PC) --- */

/* true se `c` é utilizável; senão `*why` diz o motivo (texto em português). */
bool config_validate(const echofi_config_t *c, const char **why);

/* Aplica um corpo application/x-www-form-urlencoded sobre `c`. Campos
 * ausentes (e senha em branco) mantêm o valor atual. Tempos vêm em minutos
 * (interval_min, recheck_min). Devolve false (e `*why`) se algo for inválido;
 * nesse caso `c` NÃO é alterado. */
bool config_apply_form(echofi_config_t *c, const char *body, const char **why);

/* Valor decodificado de `key` no corpo; devolve o tamanho ou -1 se ausente
 * ou se não couber em `n` bytes. */
int config_form_get(const char *body, const char *key, char *out, size_t n);

/* Escapa &, <, >, ", ' para colocar em HTML. Sempre termina `out` com NUL. */
void config_html_escape(const char *in, char *out, size_t n);

/* IPv4 em texto decimal pontuado ("192.168.1.106"). */
bool config_ipv4_valid(const char *s);

/* --- NVS (config.c) --- */

/* Carrega da NVS (ou usa os padrões do build). Chame depois do nvs_flash_init. */
esp_err_t config_load(void);
esp_err_t config_save(const echofi_config_t *c);
const echofi_config_t *config_get(void);
