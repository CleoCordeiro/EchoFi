# EchoFi

Detector de porta aberta no quarto com câmera e IA num ESP32, que desliga o ar quando a porta fica aberta. Projeto e plano completos (arquitetura, fases, riscos, perguntas em aberto): [Plano EchoFi](https://claude.ai/artifact/KYJXP8P1QBPXYbzBzdm61V).

## Visão geral

Uma Freenove ESP32-WROVER CAM com bateria fica de olho na porta do quarto. A cada 10 min (deep sleep entre as verificações) ela vê se o ar está ligado; se estiver, tira uma foto e uma rede neural pequena (TensorFlow Lite Micro, int8, no próprio ESP32) decide porta aberta/fechada. Aberta: aviso no alto-falante, 3 min depois nova foto, e se ainda estiver aberta desliga o ar por controle local (CoAP/DTLS), sem nuvem. Das 1h às 6h não verifica nada.

Sem LED infravermelho e sem fita refletiva: só a câmera e a IA. No escuro total a decisão fica "desconhecida" e o ar não é desligado.

## Estrutura do repositório

```
firmware/   Projeto ESP-IDF (ciclo com deep sleep, câmera, rede neural, aviso, ar)
tools/      Python no PC: fotos de treino, treino da rede, achar a porta serial
```

Veja o README de cada pasta para instruções de uso.
