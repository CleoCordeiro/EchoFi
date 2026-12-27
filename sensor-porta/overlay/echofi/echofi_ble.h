/* Configuration Bluetooth LE (starts by itself when the batteries go in and with the button held).
 * Glue between the protocol (echofi_ble_proto.c, portable) and the SDK BLE (BK7238 and BK7231N).
 * Only compiled with ECHOFI_BLE=1 (build.sh default); without it, the driver calls nothing from
 * here. */
#ifndef ECHOFI_BLE_H
#define ECHOFI_BLE_H

#include "echofi_ble_proto.h"

#define ECHOFI_BLE_IDLE_S 300  /* shut down after this long without receiving anything */
#define ECHOFI_BLE_MAX_S 900   /* and, in any case, after this long */

/* Starts the session: `app` brings the sensor functions; send/seconds_left/exit_ are handled here.
 * Returns 0 if started, 1 if already active, -1 if it could not (memory, or there was already a
 * session in this boot). */
int EchoFiBle_Start(const efb_host_t *app);
void EchoFiBle_Stop(void);
int EchoFiBle_Active(void);
int EchoFiBle_Used(void); /* there was already a session in this boot: only another boot opens it again */
unsigned EchoFiBle_SecondsLeft(void);
const char *EchoFiBle_Id(void); /* "AB12" (end of the MAC): goes into the name EchoFi-AB12 */

#endif
