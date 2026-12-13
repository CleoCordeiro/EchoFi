# Firmware EchoFi (Fase 1)

Projeto ESP-IDF. Conecta no Wi-Fi, gera tráfego regular com o roteador
(ping) e imprime uma linha por amostra de CSI na console serial.

## Pré-requisitos

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/index.html) v5.4 ou mais novo (testado com v5.5).
- Um ESP32 ou ESP32-S3 ligado por USB.

## Configurar e gravar

```bash
cd firmware
idf.py set-target esp32s3      # ou esp32, se for a placa clássica
idf.py menuconfig              # em "EchoFi": coloque o SSID e a senha do seu Wi-Fi (2,4 GHz)
idf.py build
idf.py -p COM3 flash monitor   # troque COM3 pela porta do seu ESP32
```

### SSID/senha sem digitar no menuconfig

Se preferir não deixar a senha em nenhum arquivo do projeto (nem no
`sdkconfig`, que já é ignorado pelo git), exporte as variáveis de ambiente
antes de buildar — elas têm prioridade sobre o que estiver no menuconfig:

```bash
export SSID="minharede"
export WIFI_PASSWORD="minhasenha"
idf.py build
```

No Windows (PowerShell): `$env:SSID = "minharede"` e
`$env:WIFI_PASSWORD = "minhasenha"`, antes do `idf.py build`.

No Linux/macOS a porta costuma ser algo como `/dev/ttyUSB0` ou
`/dev/cu.usbserial-*`. Se você não souber qual é, pode deixar o `idf.py` sem
`-p`: ele tenta achar sozinho na maioria dos casos.

## O que esperar no monitor

Linhas de log normais do ESP-IDF, e uma linha por amostra de CSI assim:

```
CSI,1234567,-42,6,1,aa:bb:cc:dd:ee:ff,128,3,-1,4,0,...
```

(timestamp em microssegundos, RSSI, canal, modo do sinal, MAC de quem
respondeu ao ping — normalmente o roteador —, quantidade de valores e os
valores crus do buffer de CSI.)

Essas linhas são o que `tools/collect.py` grava e rotula no PC. Veja
`../tools/README.md`.

## Por que CSI e não Wi-Fi comum

O CSI (Channel State Information) é lido do próprio rádio do ESP32 a cada
pacote recebido — não depende de nada no roteador além de ele responder ao
ping. Isso só funciona em Wi-Fi 2,4 GHz.

## Próximos passos (fora deste PR)

- Detector de movimento/presença a partir das gravações (Fase 1).
- Classificador de porta aberta/fechada (Fase 2).
- Automação local, alto-falante no próprio ESP32 e controle local do ar
  por CoAP/DTLS (Fase 3).

Mais contexto: [plano do projeto](https://claude.ai/artifact/KYJXP8P1QBPXYbzBzdm61V).
