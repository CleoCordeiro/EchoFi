/* Modo de configuração por BOOT: ao segurar o botão BOOT (GPIO0) por 5 s a
 * placa sobe a rede Wi-Fi "EchoFi-Config" (192.168.4.1) com uma página para
 * ajustar Wi-Fi, IP do ar, tempos, pausa e volume, e mirar a câmera. Os
 * ajustes vão para a NVS e a placa reinicia. Desliga sozinha após
 * CONFIG_ECHOFI_PORTAL_IDLE_S sem uso. */
#pragma once

#include <stdbool.h>

/* Depois de acordar do deep sleep pelo botão: espera até o botão completar
 * CONFIG_ECHOFI_BOOT_HOLD_MS apertado. false se soltou antes. */
bool portal_boot_held(void);

/* Sobe o AP e o servidor e só volta quando o tempo ocioso acabar ou os
 * ajustes forem salvos. Quem chama reinicia a placa em seguida. */
void portal_run(void);
