# sensor-porta — firmware do sensor de porta (fase 0)

Base: [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) para **BK7238** (módulo T1-U-HL do sensor que chegou, 26/12) e também BK7231N (CB3S), **sem fork**: o `build.sh` baixa o OpenBeken numa versão fixa (`pins.env`), aplica um *overlay* nosso e compila. O SDK do BK7231N e o mbedTLS 2.28.5 vêm fixados pelo próprio OpenBeken.

## Compilar

```bash
sudo apt install libc6:i386 libstdc++6:i386 zlib1g:i386   # o compilador do SDK é 32-bit (Linux 64-bit: antes, dpkg --add-architecture i386)
./build.sh lean [bk7238|bk7231n]   # enxuto do EchoFi -> out/<chip>-lean/ (padrão: bk7238)
./build.sh full [bk7238|bk7231n]   # OpenBeken padrão (comparação) -> out/<chip>-full/
```

A Action `.github/workflows/sensor-porta.yml` faz o mesmo e publica os `.bin` como artefatos. Para gravar no CB3S use `out/bk7231n-lean/OpenBK7231N_QIO_lean.bin` (imagem completa); para OTA do OpenBeken, `OpenBK7231N_UA_lean.bin`. Ligação do adaptador CH340: `/mnt/project-files/echofi/sensor-porta/ligacao-cb3s-ch340.png` (no projeto).

## O que tem no overlay

| Arquivo | Para quê |
|---|---|
| `overlay/obk_echofi.h` | Variante 11: desliga MQTT, Home Assistant, LED, energia, displays, IR, sensores, TuyaMCU, scripts, SSDP/mDNS/WeMo/Hue/DDP, NTP |
| `overlay/echofi_mbedtls_config.h` | mbedTLS só cliente **DTLS 1.2**, única suíte `ECDHE-ECDSA-AES128-GCM-SHA256`, só P-256; RSA só para o certificado de cliente |
| `overlay/echofi.mk` | Lista os fontes do mbedTLS que entram no link |
| `overlay/echofi/echofi_coap.*` | CoAP/CBOR mínimo (sem E/S; testado no PC) |
| `overlay/echofi/echofi_air.*` | Handshake DTLS + `GET /oic/d` + `GET /power/vs/0` (**só leitura**, sem POST) |
| `overlay/echofi/echofi_logic.*` | Decisão pura do sensor: porta aberta 3 min seguidos → desliga o ar; fechar cancela; 3 tentativas se o ar não responder; não repete até a porta fechar e abrir |
| `overlay/echofi/web/index.html` | Página de configuração `/echofi` (layout aprovado pelo Cléo em 23/12): estado, Wi-Fi, ar + certificado + teste de leitura, regra. Vira `echofi_web.h` no build |
| `overlay/echofi/echofi_settings.*` | Configuração em `echofi_config.json` (valida limites, JSON), testada no PC |
| `overlay/echofi/drv_echofi.c` | Driver `EchoFi` do OpenBeken: comandos `EchoFiHeap` e `EchoFiAirRead <ip> [porta]` |
| `overlay/remove-files.txt` | Arquivos do OpenBeken que só compilam com MQTT ligado |

O `build.sh` faz três remendos pequenos e idempotentes (`obk_config.h`, `drv_main.c`, `components.mk`); se uma atualização do OpenBeken quebrar um deles, o script para com erro.

## Medidas (build de 23/12/2026, gcc 4.9.3 do SDK)

| | OpenBeken padrão (`full`) | EchoFi (`lean`, com DTLS+CoAP) |
|---|---|---|
| App `.bin` (flash usada) | 832.873 bytes | **661.644 bytes** (−21%, com a página) |
| Código (`text`) | 825.396 | 640.600 |
| RAM estática (`data`+`bss`) | 145.220 | **131.835** |
| DTLS + CoAP + mbedTLS + driver (soma dos objetos, antes do `--gc-sections`) | n/a | ≈ 90 KB de código, ≈ 1,6 KB de RAM estática |

O BK7231N tem 256 KB de RAM. **O heap livre não sai do build**: depende do que o OpenBeken aloca ao subir. Para medir no aparelho: `EchoFiHeap` (heap livre agora) e `EchoFiAirRead <ip>` (loga heap antes/depois do handshake DTLS e no fim). Essa medição ainda não foi feita (falta o TYWI-04 chegar); só o build e o código de PC foram testados.

## Página de configuração

`python3 host/portal_dev.py 8080` abre a **mesma página** no PC com dados falsos (`http://127.0.0.1:8080/echofi`); `node host/test_portal.js 8080` percorre a página num navegador (precisa de `playwright`). No aparelho: `startDriver EchoFi`, depois `http://<ip>/echofi`. Wi-Fi usa a busca e o salvamento do próprio OpenBeken (`/cfg_wifi`), o certificado sobe por `/api/lfs/echofi/` e a configuração fica em `echofi_config.json`. Porta e pilhas aparecem como "sem leitura" até ligar o sensor.

## Teste só-leitura do ar e simulador Windows

Veja [docs/teste-ar-windows.md](docs/teste-ar-windows.md).

## Estado da fase 0

- ✅ Build lean e full compilam, versão fixa, Action pronta.
- ✅ DTLS 1.2 + CoAP compilam e linkam no BK7231N.
- ✅ Handshake e leitura validados no PC contra um "ar falso" local (mesmo código do firmware, mbedTLS 2.28.5).
- ⏳ Falta no hardware: heap livre medido, handshake real no BK7231N, leitura do ar do escritório.
- ✅ Fase 1 (parte que não precisa do sensor): decisão do timer de 3 min (`echofi_logic`), POST de desligar (`echofi_air_turn_off`: lê, só desliga se estiver ligado, confere) e descoberta OCF pelo `di`, todos testados no PC contra o ar falso. Nada disso é chamado sozinho pelo firmware ainda.
- ⏳ Com o sensor: ligar a decisão ao deep sleep/ímã do OpenBeken, guardar `tries` na flash, certificado via página → LittleFS, busca do ar pelo `di` (multicast + varredura) no lwip, medir heap.

## BK7238 (T1-U-HL) — medidas do build (26/12)
| | app .bin | flash completo (QIO) | RAM estática |
|---|---|---|---|
| lean | 630.952 B | 1.253.376 B | 78.896 B |
| full | 754.496 B | 1.253.376 B | 92.840 B |

Toolchain 64-bit (gcc 15.2 do próprio SDK, sem libs i386). O SDK injeta `-DMBEDTLS_CONFIG_FILE=tls_config.h`; o `echofi.mk` troca por `echofi_mbedtls_config.h` só nos objetos do mbedTLS 2.28.5 e do EchoFi. Gravação: `docs/gravar-t1-u-hl.md`. Ainda sem teste no aparelho.
