# Gravar o módulo T1-U-HL (BK7238) — resumo

Chip Beken BK7238, 2 MB de flash, 3,0–3,6 V. Gravação pela UART1 (a mesma ideia do CB3S).

| Módulo | Pino | GPIO | Liga em |
|---|---|---|---|
| RX1 | 16 | P10 | TX do adaptador |
| TX1 | 15 | P11 | RX do adaptador |
| CEN | 18 | — | GND por um instante (reinicia e entra em modo de gravação) |
| GND | 13 | — | GND do adaptador |
| 3V3 | 14 | — | 3,3 V (ver abaixo) |

(Log de depuração: TX2 = P0, pino 7; RX2 = P1, pino 6.)

Conferir no módulo: com a antena para cima, na borda direita os pinos de cima para baixo são 21, 20, 19, 18 (CEN), 17, 16 (RX1), 15 (TX1). Confirme com o multímetro/foto antes de soldar.

Alimentação: mantenha as pilhas do sensor como fonte; ligue só GND, TX e RX do adaptador (VCC do adaptador fica solto). Não deixe DTR/CEN do adaptador ligado sem energia (trava o CEN em baixo).

Antes de gravar: **faça backup da flash inteira (2 MB)** com BK7231GUIFlashTool ou ltchiptool; o backup guarda a configuração Tuya (pinos do ímã, LED, botão). Depois grave `OpenBK7238_QIO_lean.bin`.

Não adivinhe a função do conector H1 (5 pinos) nem do TP1: teste de continuidade até os pads do módulo.
