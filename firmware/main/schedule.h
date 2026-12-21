/* Regras de horário do ciclo: janela em que não se verifica nada (padrão
 * 1h–6h) e quanto tempo dormir. C puro, testado no PC (firmware/test_host).
 * Usa o fuso horário do TZ atual do processo (tzset). */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/* Hora de "agora" (epoch) já é plausível (relógio foi acertado por NTP)? */
bool schedule_time_is_valid(time_t now);

/* true se `t` cai em [quiet_start_h, quiet_end_h) no horário local. Aceita
 * janela que cruza a meia-noite (início > fim). Início == fim: sem janela. */
bool schedule_in_quiet(time_t t, int quiet_start_h, int quiet_end_h);

/* Segundos de `now` até a próxima vez que o relógio local marca
 * `quiet_end_h`:00:00 (sempre > 0). */
uint32_t schedule_seconds_until_hour(time_t now, int hour);

/* Quanto dormir depois de um ciclo normal: `interval_s`; mas se o próximo
 * despertar cairia dentro da janela, dorme direto até o fim dela. */
uint32_t schedule_next_sleep_s(time_t now, uint32_t interval_s,
                               int quiet_start_h, int quiet_end_h);
