# EchoFi

Aviso e desligamento automático do ar-condicionado quando a porta do quarto fica aberta. Um sensor magnético de porta Wi-Fi (Tuya TYWI-04, chip BK7231N) roda um firmware nosso, baseado no OpenBeken, e fala direto com o ar Samsung WindFree pela rede local (CoAP sobre DTLS), sem nuvem e sem servidor.

Plano aprovado: https://claude.ai/artifact/EVg5jseWDndeKQVjqKZkQZ

## Onde está cada coisa

```
sensor-porta/   Firmware do sensor (OpenBeken enxuto + driver EchoFi), build, teste de PC
.github/        Action que compila o firmware e roda os testes
```

Veja [sensor-porta/README.md](sensor-porta/README.md).

## Código do ESP32 (legado)

O projeto começou com um ESP32 (CSI, depois ESP32-CAM). Foi abandonado e todo o código está preservado na branch **`esp32-legado`** (inclui `firmware/main/air_control.c`, o cliente CoAP/DTLS do ar, e a busca OCF pelo `di`). As branches dos PRs #1, #2 e #3 (fechados sem merge) continuam no GitHub.
