/* Wi-Fi estação com reconexão rápida (canal/BSSID guardados na RTC entre
 * deep sleeps) e acerto do relógio por NTP. */
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include <time.h>

/* Conecta e espera IP. false se falhar/estourar o tempo. */
bool wifi_sta_connect(void);

/* Acerta o relógio por NTP se ele for inválido ou estiver sem sincronizar
 * há mais de 6 h (o oscilador da RTC deriva). Precisa de Wi-Fi conectado. */
void wifi_sta_sync_time_if_needed(void);

/* IP atual em texto (para o log do modo de configuração). */
const char *wifi_sta_ip_str(void);

/* Desliga o rádio antes de dormir. */
void wifi_sta_stop(void);
