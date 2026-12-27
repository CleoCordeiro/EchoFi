/* Bluetooth LE de configuração (liga sozinho ao pôr as pilhas e com o botão segurado). Cola entre o
 * protocolo (echofi_ble_proto.c, portátil) e o BLE do SDK (BK7238 e BK7231N).
 * Só compila com ECHOFI_BLE=1 (padrão do build.sh); sem ele, o driver não chama nada daqui. */
#ifndef ECHOFI_BLE_H
#define ECHOFI_BLE_H

#include "echofi_ble_proto.h"

#define ECHOFI_BLE_IDLE_S 120  /* desliga depois de tanto tempo sem receber nada */
#define ECHOFI_BLE_MAX_S 900   /* e, de qualquer jeito, depois de tanto tempo */

/* Inicia a sessão: `app` traz as funções do sensor; send/seconds_left/exit_ ficam por conta daqui.
 * Devolve 0 se iniciou, 1 se já está ativa, -1 se não deu (memória, ou já houve uma sessão neste boot). */
int EchoFiBle_Start(const efb_host_t *app);
void EchoFiBle_Stop(void);
int EchoFiBle_Active(void);
int EchoFiBle_Used(void); /* já houve sessão neste boot: só outro boot abre de novo */
unsigned EchoFiBle_SecondsLeft(void);
const char *EchoFiBle_Id(void); /* "AB12" (final do MAC): vai no nome EchoFi-AB12 */

#endif
