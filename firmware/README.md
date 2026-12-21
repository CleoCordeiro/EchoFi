# Firmware EchoFi

Projeto ESP-IDF para a **Freenove ESP32-WROVER CAM** (ESP32-D0WD-V3, 4 MB de
flash, 8 MB de PSRAM, câmera OV3660). Detecta porta aberta com câmera + rede
neural e desliga o ar quando a porta fica aberta, dormindo (deep sleep)
entre as verificações.

## Ciclo

1. A cada 10 min (`ECHOFI_CHECK_INTERVAL_S`) a placa acorda.
2. Das 1h às 6h (`ECHOFI_QUIET_START_H`/`END_H`) ela dorme direto até as 6h.
3. Conecta no Wi-Fi e pergunta ao ar (controle local CoAP/DTLS) se está ligado. Desligado: dorme 10 min.
4. Ligado: foto da porta e a rede decide. Fechada: dorme 10 min.
5. Aberta: toca o aviso no alto-falante, dorme 3 min (`ECHOFI_RECHECK_DELAY_S`) e tira nova foto. Ainda aberta: desliga o ar. Senão volta ao ciclo de 10 min.

Só desliga o ar com a rede segura (`ECHOFI_OPEN_THRESHOLD_PCT`, padrão 80%).
Foto escura demais (sem LED IR, no escuro a porta não aparece), rede em
dúvida, sem modelo ou ar inalcançável: nada é desligado.

## Pré-requisitos

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/index.html) v5.4 ou mais novo.
- Acesso à internet no primeiro build (baixa `esp32-camera` e `esp-tflite-micro` do Component Registry).

## Compilar e gravar

```bash
cd firmware
idf.py set-target esp32
export SSID="minharede" WIFI_PASSWORD="minhasenha"   # PowerShell: $env:SSID = "..."
idf.py build
idf.py flash monitor        # sem -p ele acha a porta; ou -p COM4
```

Sem cartão SD: o leitor nunca é inicializado. O sensor é colocado em
standby antes de cada sono (a Freenove não liga o pino PWDN).

## Modelo da IA

Sem `firmware/model/door.tflite` o firmware compila e roda, mas a decisão é
sempre "desconhecida". Veja `../tools/README.md` para tirar as fotos e
treinar. O modelo é embutido no próximo `idf.py build`.

## Alto-falante (MAX98357A)

BCLK GPIO13, LRC GPIO15, DIN GPIO14 (livres por não haver cartão SD;
mudam no menuconfig). Volume e quantidade de bipes também.

## Testes no PC

`test_host/run.sh` testa (com gcc, sem ESP-IDF) o pré-processamento da foto,
a regra de decisão e as regras de horário.

## Pendências

- Controle local do ar (`main/air_control.c`): falta portar o cliente
  CoAP/DTLS validado no PC. Até lá o ar é tratado como inalcançável e o
  firmware não desliga nada.
- Este código ainda não foi compilado com o ESP-IDF real nem rodou na placa.
