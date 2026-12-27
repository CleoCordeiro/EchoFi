# Atualização pela internet (pedida no app, baixada pelo sensor)

Nada acorda o sensor de fora. O app deixa o pedido no Firebase e o sensor o vê quando acorda:
quando a porta mexe, no botão e, com a porta fechada, a cada 12 h.

## Pedido e andamento
- App grava em `settings/<id>`: `update` (número da versão) e `update_id` (segundos desde 1970 do
  toque). Apagar os dois cancela (vale se o sensor ainda não começou).
- Sensor grava em `sensors/<id>`: `fw` (versão que roda), `fw_req` (o `update_id` atendido),
  `fw_state` (`downloading`, `waiting`, `battery`, `failed` ou `""`) e `fw_err` (motivo).
  Terminou quando `fw` chega à versão pedida.
- Versão publicada: `https://ecofy-479d7.web.app/fw/bk7238.json`
  (`version`, `file`, `size`, `notes`).

"Esperando o sensor acordar" = há `update` maior que `fw` e `fw_req` diferente de `update_id`.
Sensor sem `fw` é de antes disto e precisa de uma instalação pela rede local.

## O que o sensor faz
- Só baixa versão **maior** que a dele, com a porta **fechada** e pilha a partir de 20%.
  Se a porta abre, larga o download (desligar o ar vem primeiro) e tenta na próxima vez.
- Baixa em pedaços de 4 KB; só grava o cabeçalho (o que faz o bootloader instalar) depois de
  conferir a assinatura e a marca de versão assinada. Queda de rede ou de pilha no meio não muda nada.
- Até 3 tentativas por pedido, uma por despertar, 5 min cada. Depois `failed`; um novo toque no app
  (novo `update_id`) recomeça.

## Chave do ar
O arquivo publicado vem da CI e **não tem** a chave do ar. Por isso o sensor, ao ligar e antes de
atualizar, copia para os arquivos (LittleFS) a chave que veio embutida no firmware atual, se ainda
não estiver lá. **A primeira instalação deste firmware tem de ser a compilada no PC com a chave**
(`ECHOFI_CERT_DIR`, ver atualizacao-assinada.md): um arquivo da CI apagaria a chave embutida antes
de ela ser copiada.

## Aplicar pela primeira vez (cada passo com o OK do Cléo)
1. Publicar `firebase/database.rules.json` no console. Sem isso o banco recusa o envio inteiro.
2. No PC: compilar com a chave, assinar, instalar pela rede local com o sensor acordado.
   Conferir em `/echofi/api/state` que `cert` continua `true`.
3. Instalar o app com a tela de atualização.
4. Daí em diante, para cada versão: subir `ECHOFI_FW_VERSION` em `pins.env`, esperar a CI e rodar
   `python sensor-porta/tools/publicar.py <execução> --chave <echofi-firmware.key>`.
5. No app, tocar em atualizar e mexer a porta (ou apertar o botão do sensor).

## Plano grátis
Hosting no Spark: 10 GB guardados e 10 GB de tráfego por mês (conferido em 27/12/2026). Um arquivo
tem cerca de 560 KB. https://firebase.google.com/docs/hosting/usage-quotas-pricing

## Testado
No PC: conferência de versão e assinatura (`host/test_fw.py`), download em pedaços contra um servidor
TLS local (`host/test_download.py`), regra de quando baixar (`host/test_update`), regras do banco no
emulador. O mesmo código e a mesma configuração do mbedTLS falaram com `ecofy-479d7.web.app` pelo PC (cadeia
GTS Root R1; resposta 404, pois nada foi publicado). **Nada rodou na placa.**
