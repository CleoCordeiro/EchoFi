# Configuração por Bluetooth LE (protocolo GATT)

O sensor configura Wi-Fi, ar-condicionado, regra e certificado por Bluetooth LE, pensando num app Android futuro. Este documento é o contrato: o app só precisa seguir o que está aqui. **Nada disto foi testado no aparelho** (nem a abertura automática, nem a descoberta de pinos); o protocolo foi testado no PC contra o mesmo código do firmware (veja "Testar no PC").

> Vale para o BK7238 (T1-U-HL, o sensor) e o BK7231N: o protocolo é o mesmo.

## Quando o Bluetooth fica ligado

- **Sozinho, só enquanto faltar configurar:** ~8 s depois de pôr as pilhas ou de um reinício comum, se faltar Wi-Fi, ar, pino do ímã ou certificado. É assim que se faz a primeira configuração: não depende do botão. Sensor já configurado só abre pelo botão.
- **Desligado no dia a dia.** Quando o sensor acorda do deep sleep (ímã ou timer), o Bluetooth não sobe.
- **Pelo botão, sem tirar as pilhas:** segurar o botão por **5 s seguidos**.
  - Pino do botão já conhecido (função `Button` no OpenBeken): o aperto também acorda o sensor do deep sleep; continue segurando até completar 5 s acordado.
  - Pino ainda desconhecido: com o sensor acordado, vale qualquer pino sem função que saia do repouso por 5 s. Se o pino do ímã já estiver configurado, o firmware grava o pino achado como `Button`. Enquanto o ímã não estiver configurado, abrir ou fechar a porta por 5 s também abre o Bluetooth.
  - O LED só pisca depois que o Bluetooth abre. Um botão já apertado na primeira leitura depois do boot conta como repouso: solte e aperte de novo (só com o pino desconhecido).
  - Enquanto o sensor dorme contando o tempo de porta aberta, o botão não o acorda (o chip não tem como ler quanto falta, e acordar recomeçaria a contagem). Feche a porta, ou espere a contagem acabar, e segure de novo.
- Também liga com o comando `EchoFiBle` (console/UART).
- **Fica ativo até 5 min sem tráfego** (`ECHOFI_BLE_IDLE_S`, renova a cada mensagem do app) e no máximo 15 min (`ECHOFI_BLE_MAX_S`). O app pode encerrar antes com `EXIT` ou `SAVE`.
- Enquanto está ativo, o driver mantém o sensor acordado, para o deep sleep não cortar a sessão.
- **Uma sessão por boot.** A pilha BLE do SDK não descarrega; no fim da sessão ela só desconecta e para de anunciar. Segurar o botão depois de uma sessão encerrada reinicia o sensor sozinho e abre outra; não precisa tirar as pilhas.
- A página Wi-Fi (`/echofi`, modo AP) continua existindo como plano B.

## Segurança: senha do Bluetooth

Não há pareamento do BLE; a proteção é uma **senha própria** do sensor, em cima da janela curta em que o Bluetooth fica ligado.

- **Senha de fábrica: `echofi`.** Enquanto for essa, `GET` mostra `pass_default: true` e o app deve mandar o usuário trocá-la (`SETPASS`). A nova senha (4 a 31 caracteres ASCII imprimíveis) fica em `echofi_ble_pass` no LittleFS. Para voltar à de fábrica: comando `EchoFiBle resetpass` na UART (ou apagar a configuração do sensor).
- **Sem autenticar só funcionam `HELLO`, `AUTH` e `EXIT`**; o resto responde `{"ok":false,"err":"auth"}`.
- **Desafio e resposta, a senha não viaja.** `HELLO` devolve `nonce` (8 bytes aleatórios, hex). O app calcula `HMAC-SHA256(chave = senha em UTF-8, mensagem = nonce em bytes)` e manda os 32 bytes em `AUTH`. Cada nonce vale uma tentativa (um erro exige novo `HELLO`). **5 erros encerram a sessão.**
- **Trocar a senha (`SETPASS`)**, só depois do `AUTH`: o `AUTH` ok devolve `n2` (8 bytes, hex, vale para uma troca). O app manda `[len][novaSenha XOR keystream]`, com `keystream = HMAC-SHA256(chave = senha atual, mensagem = n2 + "pw")` (usa os primeiros `len` bytes; `len` = 4..31). Quem escuta o ar não lê a senha nova, e o `n2` muda a cada troca (replay não repete). A resposta traz o novo `n2`.
- O que **não** protege: a conversa em si não é criptografada (Wi-Fi e certificado seguem em claro no ar depois do login). O app nunca lê de volta a senha do Wi-Fi nem o certificado (`GET` só diz se existem). Se isso for pouco, o próximo passo é cifrar a carga com uma chave derivada da senha.
- Senha de fábrica é pública: quem apertar o botão do sensor ainda sem trocar a senha consegue configurar. Por isso o app deve forçar a troca na primeira conexão.

## GATT

Anúncio: nome `Ecofy-XXXX` (firmware anterior: `EchoFi-XXXX`; o app aceita os dois) (XXXX = final do endereço MAC do Wi-Fi) e o UUID do serviço (resposta de varredura). Intervalo de 100 ms. O sensor é periférico, sem pareamento, MTU padrão (23): **todo pacote tem no máximo 20 bytes**; não precisa negociar MTU.

| | UUID | Propriedades |
|---|---|---|
| Serviço | `e5c0f100-7b0e-4f6c-9a3d-0e6b3e8d1f00` | |
| RX (app → sensor) | `e5c0f101-7b0e-4f6c-9a3d-0e6b3e8d1f00` | Write, Write Without Response |
| TX (sensor → app) | `e5c0f102-7b0e-4f6c-9a3d-0e6b3e8d1f00` | Notify (precisa habilitar o CCCD antes) |

Fluxo: conectar → habilitar notificações no TX → `HELLO` → `AUTH` (senha de fábrica `echofi`; se `default` vier `true`, `SETPASS`) → um pedido por vez, esperando a resposta de cada um (o sensor responde `busy` se chegar outro quadro antes de terminar o anterior).

## Quadros e pedaços

Uma mensagem é um **quadro** `[op][carga...]`, de até 640 bytes. Como o pacote tem 20 bytes, o quadro vai em **pedaços**:

```
byte 0 do pedaço:  bit 7 = primeiro   bit 6 = último   bits 0-5 = número do pedaço (começa em 0, soma 1, volta a 0 após 63)
bytes 1..19:       até 19 bytes do quadro
```

Um pedaço "primeiro" sempre recomeça a montagem, então um quadro quebrado não desalinha os seguintes. Pedaço perdido ou quadro maior que 640 bytes → o sensor responde `{"ok":false,"err":"frame"}`. O mesmo formato vale nas notificações do TX. Escreva no RX sem resposta (Write Without Response) para ir mais rápido.

## Operações

Resposta = mesmo `op` com o bit 7 ligado (`op | 0x80`), com a carga em **JSON UTF-8**: `{"ok":true,...}` ou `{"ok":false,"err":"<código>"}`. Operação desconhecida ou quadro dropado por ocupação responde com `op` `0xFF`.

| op | Nome | Carga do pedido | Resposta (além de `ok`) |
|---|---|---|---|
| 0x01 | `HELLO` | 1 byte: versão do app (1) | `proto` (1), `id` ("AB12"), `nonce` (hex, para o `AUTH`), `authed`, `file_max` (3072), `data_max` (400), `left` (segundos até desligar) |
| 0x02 | `GET` | — | `wifi{ssid,ip,rssi,ok,staged}`, `cfg{di,ip,port,wait_s,retry_s,max_tries,door_inv}`, `pins{door,btn,pull,level}` (`-1` = sem pino; `level` é o nível atual do ímã), `cert{pem,key}` (existem?), `test{state,text}`, `pass_default`, `heap`, `left`, `battery_mv` (tensão das pilhas) e `battery_pct` (0-100); `-1` = ainda sem leitura |
| 0x03 | `WIFI` | `ssid` `0x00` `senha` (ssid 1-32 bytes; senha vazia = rede aberta, ou 8-63 bytes) | só guarda; vale no `SAVE` |
| 0x04 | `CFG` | JSON de até 259 bytes com qualquer destes campos: `di`, `ip`, `port`, `wait_s` (30-3600), `retry_s` (10-600), `max_tries` (1-10), `door_inv` (0/1; 1 = pino em nível alto com a porta fechada), `door_pin` e `btn_pin` (número do GPIO; 255 = nenhum), `door_pull` (0 nenhuma, 1 para cima, 2 para baixo) | grava na hora (`echofi_config.json`) |
| 0x05 | `FILE_BEGIN` | `slot`(1 byte: 1 = `client.pem`, 2 = `client.key`) `total`(u16 LE, ≤ 3072) `crc32`(u32 LE, o mesmo do zlib) | prepara |
| 0x06 | `FILE_DATA` | `offset`(u16 LE, tem que ser sequencial) + até 400 bytes | |
| 0x07 | `FILE_END` | — | confere tamanho e CRC e grava em `echofi/client.pem` ou `.key` |
| 0x08 | `SCAN` | — | `found[{di,ip,port,name}]`, só ar-condicionado; `name` é o de `echofi/nomes.json` ou `Ar-condicionado` (varredura da rede, ~20 s: use timeout de 30 s; o sensor precisa estar no Wi-Fi) |
| 0x09 | `TEST` | — | começa a leitura do ar (só lê, nunca manda comando); o resultado aparece em `GET` → `test` |
| 0x0A | `SAVE` | — | aplica o Wi-Fi guardado e **reinicia** em ~2 s |
| 0x0B | `EXIT` | — | encerra a sessão; descarta o Wi-Fi guardado |
| 0x0C | `AUTH` | 32 bytes: HMAC-SHA256(senha, nonce do `HELLO`) | `n2` (hex), `default` (ainda é a senha de fábrica?); erro: `auth` + `left` (tentativas) |
| 0x0D | `SETPASS` | `len`(1 byte, 4-31) + nova senha XOR keystream (veja Segurança) | novo `n2` |
| 0x0E | `PINS` | opcional, 1 byte: puxada durante a leitura (1 para cima, 2 para baixo) | `mask` (GPIOs que podem ser lidos, um bit por pino), `level` (nível de cada um), `pull` |

Códigos de erro: `auth` (não autenticado ou senha errada), `bad_arg`, `bad_len`, `frame`, `busy`, `state` (sem arquivo aberto), `offset`, `short`, `crc`, `too_big`, `no_mem`, `fs`, `fail`, `bad_state` (`TEST` sem ar escolhido), `op`.

Ordem típica de um app: `HELLO` → `AUTH` → (`SETPASS`) → `GET` → `PINS` (se `pins.door` for -1) → `WIFI` → `SCAN` → `CFG` com o `di` escolhido → `FILE_*` (pem e key) → `TEST` → `GET` até `test.state` = `done` → `SAVE`.

## Descobrir os pinos do ímã e do botão

O pino do ímã e o do botão deste sensor não são conhecidos, então o app os descobre com a pessoa:

1. Mandar `PINS` com puxada 1 várias vezes por segundo e pedir para aproximar e afastar o ímã. O bit de `level` que muda junto é o `door_pin`. Se nenhum mudar, repetir com puxada 2.
2. Fazer o mesmo apertando o botão: o bit que muda é o `btn_pin`.
3. Mandar `CFG` com `door_pin`, `btn_pin`, `door_pull` e `door_inv` (1 se o nível ficou alto com a porta fechada).

`PINS` só lê, nunca aciona saída. Ficam de fora os GPIOs da serial de gravação (P10 e P11). Um pino que oscila sozinho não serve: confirme repetindo o movimento. Na ferramenta: `python3 tools/echofi_ble.py pins 10 1` lê por 10 s e lista em `changed` os que mudaram.

## Testar no PC

Sem aparelho e sem Bluetooth no PC, contra o **mesmo código do protocolo do firmware**:

```bash
make -C host test_ble_proto ble_sim && host/test_ble_proto        # testes do protocolo (também em `make -C host check`)
python3 tools/echofi_ble.py --sim run "get" "pins 1" "wifi Casa senha12345" \
    'cfg {"di":"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22","wait_s":180}' "cert client.pem client.key" "air-scan" "test" "get" "save"
```

Com o sensor de verdade (PC com Bluetooth; `pip install bleak`): segure o botão por 5 s, espere ~10 s e rode o mesmo comando sem `--sim`. `python3 tools/echofi_ble.py scan` lista os sensores por perto. A ferramenta entra sozinha com a senha (`--password`, de fábrica `echofi`; `passwd NOVA` troca; no simulador, `--sim-password` define a inicial). Ela é também a referência para o app Android: `to_chunks`/`Assembler` são o formato de pedaços, `Client.login`/`set_password` a senha e `Client.send_file` o envio de arquivo.

## Custo (build de 23/12/2026, gcc 4.9.3 do SDK)

| | Flash (app `.bin`) | RAM estática |
|---|---|---|
| lean sem BLE (`ECHOFI_BLE=0`) | 607.332 B | 107.431 B |
| lean com BLE de configuração (padrão) | **798.028 B** (+190.696) | **131.271 B** (+23.840) |

A pilha BLE do SDK (`libble.a`, `rwip`) responde por quase tudo: ~175 KB de flash e ~20 KB de RAM; o nosso código (protocolo + cola) são ~3,5 KB de flash. A partição de aplicação do BK7231N tem 1156 KB, então cabe. **O heap livre real (e se o handshake DTLS cabe junto com o BLE) só se mede no aparelho**: durante uma sessão BLE há ainda a tarefa do BLE (4 KB de pilha), a nossa (6 KB) e ~1,3 KB do protocolo; fora da sessão o custo é só a RAM estática. No BK7238 (T1-U-HL): ~206 KB de flash e ~8,7 KB de RAM estática (app de 789.646 B).

Se faltar heap, `ECHOFI_BLE=0 ./build.sh lean` tira o BLE e fica a página Wi-Fi.
