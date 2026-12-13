# EchoFi

Detector de porta aberta/fechada e de presença no quarto usando só o Wi-Fi (CSI — Channel State Information) de um ESP32, sem sensores físicos. Projeto e plano completos (arquitetura, fases, riscos, perguntas em aberto): [Plano EchoFi](https://claude.ai/artifact/KYJXP8P1QBPXYbzBzdm61V).

## Visão geral

- **Fase 1 (em andamento):** firmware ESP-IDF que conecta no Wi-Fi, gera tráfego regular com o roteador e captura CSI bruto, enviando pela serial para gravação e rotulagem no PC. Base para o detector de movimento/presença.
- **Fase 2:** classificador de porta aberta/fechada treinado com as gravações, rodando no próprio ESP32.
- **Fase 3:** automação local (porta + presença) com alto-falante no próprio ESP32 para o aviso sonoro e controle local do ar (CoAP/DTLS), sem nuvem.

Tudo roda no ESP32. Não há servidor externo nem Home Assistant.

## Estrutura do repositório

```
firmware/   Projeto ESP-IDF (coleta de CSI, depois detecção e automação)
tools/      Ferramentas em Python para o PC: achar a porta serial, gravar amostras rotuladas
```

Veja o README de cada pasta para instruções de uso.
