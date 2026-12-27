# sensor-porta — firmware do sensor de porta (fase 0)

Base: [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) para **BK7238** (módulo T1-U-HL do sensor que chegou, 26/12) e também BK7231N (CB3S), **sem fork**: o `build.sh` baixa o OpenBeken numa versão fixa (`pins.env`), aplica um *overlay* nosso e compila. O SDK do BK7231N e o mbedTLS 2.28.5 vêm fixados pelo próprio OpenBeken.

## Compilar

```bash
sudo apt install libc6:i386 libstdc++6:i386 zlib1g:i386   # o compilador do SDK é 32-bit (Linux 64-bit: antes, dpkg --add-architecture i386)
./build.sh lean [bk7238|bk7231n]   # enxuto do Ecofy -> out/<chip>-lean/ (padrão: bk7238)
./build.sh full [bk7238|bk7231n]   # OpenBeken padrão (comparação) -> out/<chip>-full/
```

A Action `.github/workflows/sensor-porta.yml` faz o mesmo e publica os `.bin` e o `.rbl` como artefatos:

| Placa | Primeira gravação, pelos fios (imagem completa) | Atualização por Wi-Fi (`/ota` ou `POST /api/ota`) |
|---|---|---|
| T1-U-HL (BK7238) | `out/bk7238-lean/OpenBK7238_QIO_lean.bin` | `out/bk7238-lean/OpenBK7238_lean.rbl` |
| CB3S (BK7231N) | `out/bk7231n-lean/OpenBK7231N_QIO_lean.bin` | `out/bk7231n-lean/OpenBK7231N_lean.rbl` |

Com `assinatura.pub` no repositório, o `.rbl` precisa estar assinado: veja [docs/atualizacao-assinada.md](docs/atualizacao-assinada.md).

A atualização por Wi-Fi só aceita o `.rbl` (o arquivo começa com `RBL` e um byte zero). Os `_UA_` e `_QIO_` são para gravar pelos fios, nunca pela página `/ota`. No BK7238 a primeira gravação precisa trocar também o bootloader: o original da Tuya usa outro formato e não abre o `.rbl`. O BK7231GUIFlashTool faz isso sozinho com o arquivo QIO (grava desde o endereço 0); use "Backup and flash new firmware", que também copia a calibração do rádio para o lugar certo.

Ligação do adaptador CH340: `/mnt/project-files/echofi/sensor-porta/ligacao-cb3s-ch340.png` (no projeto).

## Chave do ar embutida (só na compilação local)

```
ECHOFI_CERT_DIR=/caminho/fora/do/repo ./build.sh lean bk7238   # pasta com client.pem e client.key
```

Sai em `out/bk7238-lean-com-chave/`, e o sensor já liga com a chave, sem enviá-la pelo app. **Os arquivos dessa pasta contêm a chave: não publique, não anexe, não commite.** A variável é recusada na CI, e sem ela o firmware sai sem chave. Uma chave enviada depois (página ou Bluetooth) vale mais que a embutida. Atualizar por Wi-Fi com um `.rbl` sem chave tira a embutida.

## O que tem no overlay

| Arquivo | Para quê |
|---|---|
| `overlay/obk_echofi.h` | Variante 11: desliga MQTT, Home Assistant, LED, energia, displays, IR, sensores, TuyaMCU, scripts, SSDP/mDNS/WeMo/Hue/DDP, NTP |
| `overlay/echofi_mbedtls_config.h` | mbedTLS só cliente **DTLS 1.2**, única suíte `ECDHE-ECDSA-AES128-GCM-SHA256`, só P-256; RSA só para o certificado de cliente |
| `overlay/echofi.mk` | Lista os fontes do mbedTLS que entram no link |
| `overlay/echofi/echofi_coap.*` | CoAP/CBOR mínimo (sem E/S; testado no PC) |
| `overlay/echofi/echofi_air.*` | Handshake DTLS + `GET /oic/d` + `GET /power/vs/0` e o desligar (`echofi_air_turn_off`: lê, só manda o POST se estiver ligado, confere) |
| `overlay/echofi/echofi_logic.*` | Decisão pura do sensor: porta aberta 3 min seguidos → desliga o ar; fechar cancela; 3 tentativas se o ar não responder; com a porta ainda aberta, confere o ar de novo a cada 10 min |
| `overlay/echofi/echofi_door.*` | A cada segundo: confirma o ímã, espera, pede Wi-Fi, manda desligar ou dorme. Sem E/S, testado no PC |
| `overlay/echofi/web/index.html` | Página de configuração `/echofi` (layout aprovado pelo Cléo em 23/12): estado, Wi-Fi, ar + certificado + teste de leitura, regra. Vira `echofi_web.h` no build |
| `overlay/echofi/echofi_settings.*` | Configuração em `echofi_config.json` (valida limites, JSON), testada no PC |
| `overlay/echofi/drv_echofi.c` | Driver `EchoFi` do OpenBeken: início, passo de 1 s, regra da porta e sono, e comandos `EchoFiHeap` e `EchoFiAirRead <ip> [porta]` |
| `overlay/echofi/echofi_{board,config_store,net,discovery,air_task,cloud_task,http,ble_host}.c`, `echofi_json.*`, `echofi_sync.*` | Placa (pinos, pilhas, LED), ajustes e certificado, rede, busca do ar, tarefas do ar e da nuvem, página e Bluetooth (interface em `echofi_app.h`); leitura de JSON; quando enviar à nuvem (testado no PC) |
| `overlay/remove-files.txt` | Arquivos do OpenBeken que só compilam com MQTT ligado |

O `build.sh` altera o OpenBeken com `tools/patch_openbeken.py` (uma função por remendo); se uma atualização do OpenBeken mudar um trecho esperado, o script para com erro. O código segue o `.clang-format` desta pasta.

## O que o build lean tira do OpenBeken

| O quê | Como | Efeito |
|---|---|---|
| MQTT, Home Assistant, LED, energia, displays, IR, sensores, TuyaMCU, scripts, SSDP/mDNS/WeMo/Hue/DDP, NTP | `overlay/obk_echofi.h` (variante 11) | já estava na fase 0 |
| Páginas web do OpenBeken: início, sobre, menu `/cfg`, IP, nome, MAC, flags, ping, loglevel, `/cm` | `ENABLE_HTTP_*` desligados + rotas fora (remendo em `new_http.c`) | `/` agora redireciona para `/echofi` |
| API REST: canais, pinos, tipos de canal, logconfig, seriallog, info, flash, `cmnd`, `fsblock`, apagar/rodar arquivo | rotas fora (remendo em `rest_interface.c`) | ficam `api/ota`, `api/reboot` e `api/lfs/` com lista fechada: lê só `echofi/nomes.json`; grava só esse, `client.pem` e `client.key` |
| `/cmd_tool` e `/startup_command` (rodavam qualquer comando sem senha, inclusive `lfs_format`) | rotas fora | os comandos seguem pela serial |
| OTA por URL (`/ota_exec`, `ota_http`) e comandos `SendGet/SendPost` | rota e registro fora; o cliente HTTP sai do link | OTA só por upload (`POST /api/ota`) |
| Comandos de script/Tasmota/canais/eventos/repetição, `alias`, `echo`, `if`, `Choice` etc. | chamadas de `*_Init` e `CMD_RegisterCommand` fora | ficam `startDriver`, pinos, `flags`/`SetFlag`, `StartupCommand`, `DeepSleep`, `OpenAP`, `SafeMode`, reboot/clear* e os `EchoFi*` |
| Bluetooth do SDK (`CFG_SUPPORT_BLE`) | **volta por padrão** para a configuração por BLE (veja abaixo); `ECHOFI_BLE=0 ./build.sh lean` tira de novo | sem BLE: −188 KB de flash e −24 KB de RAM estática; **nenhum dos dois testado no aparelho** |
| Log em RAM de 4 KB → 1 KB e nível de partida em aviso | remendo em `logging.c` | menos RAM e boot mais curto (UART a 115200 leva ~0,1 s por KB). Para depurar no aparelho: `ECHOFI_LOG_LEVEL=3 ./build.sh lean` ou `loglevel 3` |

Fica de propósito: Wi-Fi (STA e AP de configuração), `/cfg_wifi`, `/cfg_pins`, `/ota`, LittleFS, os papéis de pino `DoorSensorWithDeepSleep` (acordam do deep sleep) e o nosso driver. O mbedTLS já estava no mínimo (só DTLS 1.2 cliente, `ECDHE-ECDSA-AES128-GCM-SHA256`, P-256); o SHA-1 e o RSA ficam porque o certificado do ar e o de cliente os usam, e só dá para tirar depois de testar o handshake no ar real.

### Boot e conexão (menos tempo ligado = menos pilha)

- Reconexão rápida ligada por padrão (`OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT`): guarda canal, BSSID e a chave PSK já calculada, então não varre canais nem refaz o PBKDF2 (milhares de SHA-1 a cada boot). Se o roteador mudar de canal ou a senha mudar, a primeira falha apaga o que foi guardado e a tentativa seguinte conecta do jeito normal e guarda de novo. Só vale para configuração nova (depois de `clearConfig` ou primeira gravação); num aparelho já configurado: `SetFlag 51 1`.
- Com o pino de ímã (papel `DoorSensorWithDeepSleep`) o OpenBeken já conecta no mesmo instante do boot, sem a espera de 5 s.
- IP fixo (pula o DHCP) não foi ligado: a página `/cfg_ip` saiu e o IP do roteador é de cada casa. Dá para usar `StartupCommand` depois, se o tempo de DHCP medido no aparelho justificar.
- Não mexi nos ~0,75 s fixos de espera da calibração do rádio (SDK) nem na RAM do lwIP (`memp` 24 KB): sem o aparelho não dá para medir o risco.

## Medidas (mesmo compilador, gcc 4.9.3 do SDK, build de 23/12/2026)

| | OpenBeken padrão (`full`) | lean antes (PR #5) | **lean agora** |
|---|---|---|---|
| App `.bin` (flash usada) | 832.897 bytes | 661.644 | **607.332** (−27% vs full, −8% vs antes) |
| Código (`text`) | 825.420 | 657.216 | **603.576** |
| RAM estática (`data`+`bss`) | 145.220 | 131.835 | **107.431** (−26% vs full) |

Do ganho sobre o lean anterior: páginas e REST (−25 KB), comandos e log (−23 KB) e Bluetooth (−6,5 KB de flash e −20 KB de RAM). `tools/map_top.py <tuya.map>` lista flash e RAM por arquivo objeto (o mapa fica em `work/OpenBK7231T_App/sdk/OpenBK7231N/platforms/bk7231n/bk7231n_os/tuya.map`). O BK7231N tem 256 KB de RAM. **O heap livre não sai do build**: para medir no aparelho use `EchoFiHeap` e `EchoFiAirRead <ip>`; essa medição ainda não foi feita (falta o TYWI-04).

## Configuração por Bluetooth LE

> Vale para o BK7238 (T1-U-HL) e o BK7231N. **Ainda não testado no aparelho.**

O sensor se configura por BLE (Wi-Fi, ar, regra, certificado) para o app Android: **abre ao segurar o botão por 5 s** (sem tirar as pilhas, mesmo com o sensor dormindo depois de descoberto o pino do botão), e sozinho ~8 s depois de pôr as pilhas só enquanto faltar configurar; fica ativo ~5 min e desliga. No dia a dia fica desligado. O app também descobre os pinos do ímã e do botão. Protocolo GATT, senha (de fábrica `echofi`, trocável pelo app) e como testar no PC: [docs/ble-gatt.md](docs/ble-gatt.md). Código: `overlay/echofi/echofi_ble_proto.[ch]` (protocolo, portátil, testado no PC) e `echofi_ble.[ch]` (cola com a pilha BLE do SDK, no molde do adaptador Tuya do próprio SDK; **não testado no aparelho**). Ferramenta: `tools/echofi_ble.py` (`--sim` fala com `host/ble_sim`, o mesmo código do firmware, sem rádio).

| | Flash | RAM estática |
|---|---|---|
| lean BK7231N sem BLE (`ECHOFI_BLE=0`) | 607.332 B | 107.431 B |
| **lean BK7231N com BLE (padrão)** | 801.540 B | 131.383 B |
| lean BK7238 sem BLE (`ECHOFI_BLE=0`) | 583.264 B | 74.696 B |
| **lean BK7238 com BLE (padrão)** | 789.646 B | 83.390 B |

A pilha BLE do SDK pesa ~175 KB de flash e ~20 KB de RAM mesmo sem uso; o heap real que sobra para o DTLS só se mede no aparelho. Plano B se faltar memória: `ECHOFI_BLE=0` e a página Wi-Fi.

## Página de configuração

`python3 host/portal_dev.py 8080` abre a **mesma página** no PC com dados falsos (`http://127.0.0.1:8080/echofi`); `node host/test_portal.js 8080` percorre a página num navegador (precisa de `playwright`). No aparelho: `http://<ip>/echofi` (o driver sempre inicia sozinho). Wi-Fi usa a busca e o salvamento do próprio OpenBeken (`/cfg_wifi`), o certificado sobe por `/api/lfs/echofi/` e a configuração fica em `echofi_config.json`. A porta aparece quando há um pino de ímã. As pilhas são medidas no boot e a cada 60 s acordado (P23 em 1 liga o divisor só durante a leitura; P20 lê metade da tensão, o mesmo canal que o firmware original usa; 2,4 V = 0 %, 3,0 V = 100 %), em `battery_mv` e `battery_pct`; **não conferido no aparelho**.

## Porta, sono e ar

1. No BK7238 os pinos já vêm de fábrica: ímã no P22 (puxada para cima, `door_inv: 0`, nível alto = porta aberta) e botão no P14. Para trocar: em `/cfg_pins`, o pino do ímã recebe `DoorSensorWithDeepSleep` (pull-up), `_pd` (pull-down) ou `_NoPup` (sem pull). O mais simples é escolher pelo Bluetooth (`PINS` e `CFG`). O `build.sh` troca o driver DoorSensor do OpenBeken pelo EchoFi, que inicia sempre. Nível baixo = porta fechada; se for o contrário, `door_inv: 1` em `POST /echofi/api/config`.
2. Porta fechada: dorme até o ímã mudar. Porta aberta: dorme `wait_s` (180 s) e acorda; se ainda estiver aberta, conecta no Wi-Fi e desliga o ar. Se falhar, tenta de novo depois de `retry_s`, até `max_tries`.
3. O comando só vai para o aparelho cujo `di` é o configurado. Se o endereço mudou, procura pelo `di` e guarda o novo.
4. Dorme mesmo sem estar configurado, e aí só o ímã ou o botão acordam. Ao ligar ou reiniciar fica 2 minutos acordado para configurar; página em uso segura por 5 minutos, e Bluetooth em uso e atualização por Wi-Fi também seguram o sono. O botão segurado por 5 s acorda o sensor e abre o Bluetooth, também com a porta aberta. O LED azul (P15, BK7238) pisca uma vez no toque curto do botão e a cada abertura ou fechamento da porta (também quando o ímã acorda o sensor), em ritmo médio (0,5 s) enquanto o Bluetooth de configuração está aberto, uma vez ao salvar ou ao conectar no Wi-Fi depois de ligar, e no resto fica apagado. Com a porta aberta, acordar pelo botão recomeça a espera de 3 min (o sensor não sabe quanto já passou): o desligamento atrasa, não é cancelado. Botão preso não acorda o sensor em seguida e, nos despertares pelo relógio, só volta a valer depois de solto.
5. Ao desligar o ar, o sensor manda o comando uma vez e só marca sucesso se uma leitura confirmar o ar desligado (repete a leitura e reconecta se preciso). A falha fica em `err` no `/echofi/api/state` (passo, código do mbedTLS ou do CoAP e heap livre), também depois do sono.
5. Não existe aviso antes de desligar: aos 3 minutos o ar é desligado, sem mensagem.
6. Enquanto a porta seguir aberta, o sensor acorda a cada 10 min (relógio; o ímã continua acordando) para conferir o ar e desligar se alguém o ligou. Nessas conferências há um handshake por endereço, sem Bluetooth, e o Firebase só é usado se o ar foi desligado (uma pendência antiga é reenviada no máximo 1 vez por hora). Fechar a porta encerra. Para medir o gasto: `checks` no `/echofi/api/state` (`n`, `total_ms`, `max_ms`, `last_ms` dos despertares pelo relógio, `off` desligamentos, `fail` falhas), guardado na flash; o tempo conta desde o início do programa, sem o carregador de boot.

Tentativas e "pedido em andamento" ficam em `echofi_state` (2 bytes na flash, gravados só quando mudam).

## Teste só-leitura do ar e simulador Windows

Veja [docs/teste-ar-windows.md](docs/teste-ar-windows.md).

## Estado da fase 0

- ✅ Build lean e full compilam, versão fixa, Action pronta.
- ✅ DTLS 1.2 + CoAP compilam e linkam no BK7231N.
- ✅ Handshake e leitura validados no PC contra um "ar falso" local (mesmo código do firmware, mbedTLS 2.28.5).
- ⏳ Falta no hardware: heap livre medido, handshake real no BK7231N, leitura do ar do escritório.
- ✅ Fase 1 (parte que não precisa do sensor): decisão do timer de 3 min (`echofi_logic`), POST de desligar (`echofi_air_turn_off`: lê, só desliga se estiver ligado, confere) e descoberta OCF pelo `di`, todos testados no PC contra o ar falso.
- ✅ Configuração por BLE: protocolo + simulador + ferramenta de PC testados; cola com a pilha do SDK compila e liga, **falta testar no aparelho** (anúncio, conexão, escrita/notificação, desligar, heap).
- ✅ Ímã, deep sleep e desligar o ar ligados no driver (regra testada no PC, driver compila), **falta testar no aparelho**.
- ⏳ Com o sensor: achar o pino e a polaridade do ímã, conferir que acorda do deep sleep pelo ímã e pelo timer, medir heap e consumo.

## BK7238 (T1-U-HL) — medidas do build (lean 27/12, full 26/12)
| | app .bin | flash completo (QIO) | RAM estática |
|---|---|---|---|
| lean (padrão, com Bluetooth) | 789.646 B | 1.253.376 B | 83.390 B |
| lean sem Bluetooth (`ECHOFI_BLE=0`) | 583.264 B | 1.253.376 B | 74.696 B |
| full | 754.496 B | 1.253.376 B | 92.840 B |

Toolchain 64-bit (gcc 15.2 do próprio SDK, sem libs i386). O SDK injeta `-DMBEDTLS_CONFIG_FILE=tls_config.h`; o `echofi.mk` troca por `echofi_mbedtls_config.h` só nos objetos do mbedTLS 2.28.5 e do EchoFi. Gravação: `docs/gravar-t1-u-hl.md`. Ainda sem teste no aparelho.
