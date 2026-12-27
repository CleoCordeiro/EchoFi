# Estado do sensor no Firebase

Projeto `Ecofy` (`ecofy-479d7`), plano grátis Spark. Banco:
`https://ecofy-479d7-default-rtdb.firebaseio.com`. Regras publicadas: `firebase/database.rules.json`
(ao mudar o arquivo, publicar de novo no console). Valores públicos do projeto:
`overlay/echofi/echofi_cloud_cfg.h`.

No dia a dia o app lê **só** o Firebase. Conexão direta com o sensor fica para a primeira
configuração e a atualização.

## Identidade

- O sensor cria uma conta anônima própria no Firebase Auth no primeiro envio e guarda o token na
  flash. O uid dela é o id do sensor.
- O app entra com a conta da pessoa (método de login a escolher na tarefa do app) e manda o uid
  dela ao sensor: `{"owner":"<uid>"}` no `CFG` do Bluetooth ou em `POST /echofi/api/config`.
  Sem dono, o sensor não envia nada. `{"owner":""}` desliga o envio.
- O app descobre o id do sensor no `GET` do Bluetooth (`cloud_id`) ou em `GET /echofi/api/state`
  (`cloud.id`, com `cloud.err`). Fica vazio até o primeiro envio. Depois grava
  `usuarios/<uid da pessoa>/sensores/<id>: true`.

## `sensores/<id>` (grava o sensor; lê o sensor e o dono)

| campo | valor |
|---|---|
| `v` | 1 (versão do formato) |
| `dono` | uid de quem pode ler |
| `porta` | `"aberta"` ou `"fechada"` |
| `porta_em` | ms desde 1970, hora do servidor, da última mudança enviada |
| `visto_em` | hora do último envio |
| `bateria_mv`, `bateria_pct` | pilhas; ausentes sem leitura |
| `desligou`, `desligou_em` | `"ok"` ou `"falhou"` e quando foi enviado |
| `ip` | IP do sensor na rede local |
| `despertares`, `acordado_s`, `motivo` | medida do gasto: total de despertares, segundos acordado no ciclo anterior e por que acordou (0 ligou, 1 reinício, 3 pino, 4 relógio) |
| `aplicado` | (próxima etapa) `versao` dos ajustes já aplicados |

O sensor não tem relógio: as horas são as da chegada ao servidor. Sem internet, a mudança fica
pendente e vai no próximo despertar; `porta_em` e `desligou_em` saem então atrasados.

## Quando envia

A cada abertura e fechamento e depois de cada tentativa de desligar o ar. Espera acordado no máximo
30 s por mudança. O desligamento do ar é local e tem prioridade: ao começar, o envio em curso é
abandonado e refeito depois.

## `ajustes/<id>` (grava o dono; lê o sensor e o dono) — firmware ainda não faz

As regras já estão publicadas. Campos: `versao` (número que o app aumenta a cada mudança), `di`,
`wait_s` (30-3600), `retry_s` (10-600), `max_tries` (1-10), `atualizar` (booleano).

Desenho combinado, para a próxima tarefa do firmware:

1. Depois de enviar o estado, o sensor lê `ajustes/<id>`. Se `versao` for maior que a aplicada,
   valida com os mesmos limites do `CFG`, aplica e grava `aplicado = versao`. O app mostra "será
   aplicado na próxima vez que a porta abrir ou fechar" enquanto `aplicado < versao`.
2. Atualização com o sensor dormindo: o app grava `atualizar: true`. Ao acordar, o sensor confirma
   em `aplicado`, fica acordado (até 15 min) e o app envia o arquivo direto para `ip`. Só dorme
   depois de terminar.
3. Primeira configuração: não dormir com o celular conectado; dormir ao concluir, em 2 min se
   ninguém conectar e no máximo em 15 min.

A janela de 300 s depois de usar a página só sai quando o app já usar o Firebase.

## Não testado no aparelho

Nada disto rodou na placa. No PC, o mesmo código e a mesma configuração do mbedTLS fecharam TLS com
`identitytoolkit` e `securetoken` (cadeia conferida com a GTS Root R1). O banco (`firebaseio.com`) só
tem certificado RSA: por isso o envio oferece ECDHE-ECDSA e ECDHE-RSA. `python tools/tls_banco.py`
confere no PC o que o banco aceita. Falha no envio aparece em `cloud.err`, com o número do alerta do
servidor (`alerta 40` = nada em comum) ou o motivo da recusa do certificado (`cert 0x..`). Falta medir o
heap durante o envio, também com o Bluetooth ligado, e o gasto de pilha por evento.
