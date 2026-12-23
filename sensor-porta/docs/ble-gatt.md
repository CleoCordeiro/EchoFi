# Configuração por Bluetooth LE (protocolo GATT)

O sensor configura Wi-Fi, ar-condicionado, regra e certificado por Bluetooth LE, pensando num app Android futuro. Este documento é o contrato: o app só precisa seguir o que está aqui. **Nada disto foi testado no aparelho** (o TYWI-04 ainda não chegou); o protocolo foi testado no PC contra o mesmo código do firmware (veja "Testar no PC").

## Quando o Bluetooth fica ligado

- **Desligado no dia a dia.** Não sobe no boot: o rádio e a tarefa do BLE só começam quando alguém pede.
- **Acionado pelo botão:** com o sensor acordado, segurar o botão (pino com função `Button` na configuração de pinos do OpenBeken) por **5 s seguidos**. Também liga com o comando `EchoFiBle` (console/UART).
- **Fica ativo até 5 min sem tráfego** (`ECHOFI_BLE_IDLE_S`, renova a cada mensagem do app) e no máximo 15 min (`ECHOFI_BLE_MAX_S`). O app pode encerrar antes com `EXIT` ou `SAVE`.
- Enquanto está ativo, o driver mantém o sensor acordado (`DSTime clear` a cada segundo, se o driver DoorSensor estiver ligado), para o deep sleep não cortar a sessão.
- **Uma sessão por boot.** A pilha BLE do SDK não descarrega; no fim da sessão ela só desconecta e para de anunciar. Para configurar de novo, reinicie (o deep sleep já reinicia o aparelho).
- A página Wi-Fi (`/echofi`, modo AP) continua existindo como plano B.

## Segurança

Não há pareamento: quem estiver perto do sensor **durante a janela aberta pelo botão** consegue escrever a configuração. O que mitiga: a janela exige apertar o botão no aparelho; o app nunca lê de volta a senha do Wi-Fi nem o certificado (o `GET` só diz se existem). Se isso não bastar, o próximo passo é um código de 6 dígitos impresso na etiqueta, usado como chave de uma assinatura nos quadros.

## GATT

Anúncio: nome `EchoFi-XXXX` (XXXX = final do endereço MAC do Wi-Fi) e o UUID do serviço (resposta de varredura). Intervalo de 100 ms. O sensor é periférico, sem pareamento, MTU padrão (23): **todo pacote tem no máximo 20 bytes**; não precisa negociar MTU.

| | UUID | Propriedades |
|---|---|---|
| Serviço | `e5c0f100-7b0e-4f6c-9a3d-0e6b3e8d1f00` | |
| RX (app → sensor) | `e5c0f101-7b0e-4f6c-9a3d-0e6b3e8d1f00` | Write, Write Without Response |
| TX (sensor → app) | `e5c0f102-7b0e-4f6c-9a3d-0e6b3e8d1f00` | Notify (precisa habilitar o CCCD antes) |

Fluxo: conectar → habilitar notificações no TX → mandar `HELLO` → um pedido por vez, esperando a resposta de cada um (o sensor responde `busy` se chegar outro quadro antes de terminar o anterior).

## Quadros e pedaços

Uma mensagem é um **quadro** `[op][carga...]`, de até 520 bytes. Como o pacote tem 20 bytes, o quadro vai em **pedaços**:

```
byte 0 do pedaço:  bit 7 = primeiro   bit 6 = último   bits 0-5 = número do pedaço (começa em 0, soma 1, volta a 0 após 63)
bytes 1..19:       até 19 bytes do quadro
```

Um pedaço "primeiro" sempre recomeça a montagem, então um quadro quebrado não desalinha os seguintes. Pedaço perdido ou quadro maior que 520 bytes → o sensor responde `{"ok":false,"err":"frame"}`. O mesmo formato vale nas notificações do TX. Escreva no RX sem resposta (Write Without Response) para ir mais rápido.

## Operações

Resposta = mesmo `op` com o bit 7 ligado (`op | 0x80`), com a carga em **JSON UTF-8**: `{"ok":true,...}` ou `{"ok":false,"err":"<código>"}`. Operação desconhecida ou quadro dropado por ocupação responde com `op` `0xFF`.

| op | Nome | Carga do pedido | Resposta (além de `ok`) |
|---|---|---|---|
| 0x01 | `HELLO` | 1 byte: versão do app (1) | `proto` (1), `id` ("AB12"), `file_max` (3072), `data_max` (400), `left` (segundos até desligar) |
| 0x02 | `GET` | — | `wifi{ssid,ip,rssi,ok,staged}`, `cfg{di,ip,port,wait_s,retry_s,max_tries}`, `cert{pem,key}` (existem?), `test{state,text}`, `heap`, `left` |
| 0x03 | `WIFI` | `ssid` `0x00` `senha` (ssid 1-32 bytes; senha vazia = rede aberta, ou 8-63 bytes) | só guarda; vale no `SAVE` |
| 0x04 | `CFG` | JSON de até 255 bytes com qualquer destes campos: `di`, `ip`, `port`, `wait_s` (30-3600), `retry_s` (10-600), `max_tries` (1-10) | grava na hora (`echofi_config.json`) |
| 0x05 | `FILE_BEGIN` | `slot`(1 byte: 1 = `client.pem`, 2 = `client.key`) `total`(u16 LE, ≤ 3072) `crc32`(u32 LE, o mesmo do zlib) | prepara |
| 0x06 | `FILE_DATA` | `offset`(u16 LE, tem que ser sequencial) + até 400 bytes | |
| 0x07 | `FILE_END` | — | confere tamanho e CRC e grava em `echofi/client.pem` ou `.key` |
| 0x08 | `SCAN` | — | `found[{di,ip,port}]` (varredura da rede, ~10 s: use timeout de 30 s; o sensor precisa estar no Wi-Fi) |
| 0x09 | `TEST` | — | começa a leitura do ar (só lê, nunca manda comando); o resultado aparece em `GET` → `test` |
| 0x0A | `SAVE` | — | aplica o Wi-Fi guardado e **reinicia** em ~2 s |
| 0x0B | `EXIT` | — | encerra a sessão; descarta o Wi-Fi guardado |

Códigos de erro: `bad_arg`, `bad_len`, `frame`, `busy`, `state` (sem arquivo aberto), `offset`, `short`, `crc`, `too_big`, `no_mem`, `fs`, `fail`, `bad_state` (`TEST` sem ar escolhido), `op`.

Ordem típica de um app: `HELLO` → `GET` → `WIFI` → `SCAN` → `CFG` com o `di` escolhido → `FILE_*` (pem e key) → `TEST` → `GET` até `test.state` = `done` → `SAVE`.

## Testar no PC

Sem aparelho e sem Bluetooth no PC, contra o **mesmo código do protocolo do firmware**:

```bash
make -C host test_ble_proto ble_sim && host/test_ble_proto        # testes do protocolo (também em `make -C host check`)
python3 tools/echofi_ble.py --sim run "hello" "get" "wifi Casa senha12345" \
    'cfg {"di":"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22","wait_s":180}' "cert client.pem client.key" "air-scan" "test" "get" "save"
```

Com o sensor de verdade (PC com Bluetooth; `pip install bleak`): segure o botão por 5 s e rode o mesmo comando sem `--sim`. `python3 tools/echofi_ble.py scan` lista os sensores por perto. A ferramenta é também a referência para o app Android: `to_chunks`/`Assembler` são o formato de pedaços, `Client.send_file` o envio de arquivo.

## Custo (build de 23/12/2026, gcc 4.9.3 do SDK)

| | Flash (app `.bin`) | RAM estática |
|---|---|---|
| lean sem BLE (`ECHOFI_BLE=0`) | 607.332 B | 107.431 B |
| lean com BLE de configuração (padrão) | **795.732 B** (+188.400) | **131.271 B** (+23.840) |

A pilha BLE do SDK (`libble.a`, `rwip`) responde por quase tudo: ~175 KB de flash e ~20 KB de RAM; o nosso código (protocolo + cola) são ~3,5 KB de flash. A partição de aplicação do BK7231N tem 1156 KB, então cabe. **O heap livre real (e se o handshake DTLS cabe junto com o BLE) só se mede no aparelho**: durante uma sessão BLE há ainda a tarefa do BLE (4 KB de pilha), a nossa (6 KB) e ~1,3 KB do protocolo; fora da sessão o custo é só a RAM estática. Se faltar heap, `ECHOFI_BLE=0 ./build.sh lean` tira o BLE e fica a página Wi-Fi.
