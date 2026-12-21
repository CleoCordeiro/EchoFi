/* Controle LOCAL do ar-condicionado Samsung WindFree (CoAP sobre DTLS,
 * porta 49154), sem nuvem e sem token. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    AIR_ERROR = -1, /* não deu para falar com o ar */
    AIR_OFF = 0,
    AIR_ON = 1,
} air_power_t;

air_power_t air_get_power(void);

/* true se o ar confirmou o desligamento. */
bool air_turn_off(void);

/* ---- Escolha do ar (usada pela página de configuração) ---- */

/* Um aparelho achado na rede pela descoberta OCF. */
typedef struct {
    char di[37];       /* identificador OCF (UUID), o que define "qual ar" */
    char ip[16];       /* IP de agora (pode mudar; o di não) */
    uint16_t port;     /* porta segura DTLS de agora (também pode mudar) */
    uint8_t mac[6];
    bool mac_ok;       /* MAC lido da tabela ARP depois da resposta */
} air_found_t;

/* Procura aparelhos OCF (ares, lavadora...) na rede: multicast + varredura
 * unicast da sub-rede (~7 s; timeout_ms é ignorado). Só o multicast acha
 * poucos aparelhos.
 * Preenche até max itens, sem repetidos. Retorna quantos achou. Precisa de
 * Wi-Fi conectado. Não depende do certificado: só mostra quem respondeu. */
int air_scan(air_found_t *out, int max, int timeout_ms);

/* di escolhido (NVS "echofi"/"air_di", ou CONFIG_ECHOFI_AIR_DI). false se nenhum. */
bool air_get_selected(char di[37]);

/* Grava o di escolhido na NVS. A partir daí o firmware acha o IP e a porta
 * sozinho a cada ciclo e confere o di dentro da conexão antes de qualquer
 * comando. */
bool air_select(const char *di);
