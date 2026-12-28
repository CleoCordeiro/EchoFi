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
  `users/<uid da pessoa>/sensors/<id>: true`.

## `sensors/<id>` (grava o sensor; lê o sensor e o dono)

| campo | valor |
|---|---|
| `v` | 1 (versão do formato) |
| `owner` | uid de quem pode ler |
| `door` | `"open"` ou `"closed"` |
| `door_at` | ms desde 1970, hora do servidor, da última mudança enviada |
| `seen_at` | hora do último envio |
| `battery_mv`, `battery_pct` | pilhas; ausentes sem leitura |
| `air_off`, `air_off_at` | `"ok"` ou `"failed"` e quando foi enviado |
| `ip` | IP do sensor na rede local |
| `wakeups`, `awake_s`, `wake_reason` | medida do gasto: total de despertares, segundos acordado no ciclo anterior e por que acordou (0 ligou, 1 reinício, 3 pino, 4 relógio) |
| `applied`, `applied_at` | `version` dos ajustes aplicados por último e quando |
| `fw`, `fw_req`, `fw_state`, `fw_err` | versão do firmware e andamento da atualização |

O sensor não tem relógio: as horas são as da chegada ao servidor. Sem internet, a mudança fica
pendente e vai no próximo despertar; `door_at` e `air_off_at` saem então atrasados.

## Troca dos nomes antigos (português)

O firmware e o app antigos usam `sensores`, `usuarios` e `ajustes`. Por isso as regras publicam as duas
árvores. Ordem: 1) publicar as regras; 2) conferir que não há ajuste pendente no app; 3) instalar o app
novo; 4) gravar o firmware novo; 5) abrir e fechar a porta (o estado vai para `sensors/<id>`); 6) abrir o
app, que anota o sensor em `users/<uid>` e sobe a casa. O dono e os ajustes guardados no sensor não mudam.
Depois de testado, tirar a árvore antiga das regras e apagar os dados dela.

## Quando envia

A cada abertura e fechamento, quando o ar é desligado e quando desligar falha (nas conferências de 10 min com a porta aberta, só quando desliga; ar que já estava desligado não é notícia). Espera acordado no máximo
30 s por mudança. O desligamento do ar é local e tem prioridade: ao começar, o envio em curso é
abandonado e refeito depois.

## `users/<uid>` (só a própria conta lê e grava)

`sensors/<id>: true` anota quais sensores são da conta. `home` é a cópia que o app grava para outro
celular ver o sensor só entrando na conta: `sensor` (id atual, `""` depois de removido), `name`, `room`,
`rooms`, `airs/<di>` (`name`, `seen`, `room`) e `target` (`di`, `wait_s`, `retry_s`, `max_tries`).
Nunca vai senha nem rede do Wi-Fi, chave de acesso do ar ou tema; as regras recusam campo fora da lista.

A junção é campo a campo (`app/src/main/assets/sync.js`): o que o celular mudou ou que falta na conta
sobe; o resto vem da conta. Nomes iguais ao padrão do app não sobem.

As regras são testadas no emulador: `cd firebase/teste && npm install && npm test`.

## `settings/<id>` (grava o dono; lê o sensor e o dono)

Campos: `version` (inteiro que o app aumenta a cada mudança: os segundos desde 1970), `di`, `wait_s`
(30-3600), `ip` e `port` (endereço do ar, se o app souber), `retry_s` (10-600), `max_tries` (1-10), `update` e `update_id` (atualização: ver atualizacao-pela-internet.md). O app
grava o conjunto inteiro, não só o que mudou.

Depois de cada envio de estado, na mesma conexão, o sensor lê `settings/<id>`. Se `version` for diferente
da que ele aplicou por último, valida com os limites do `CFG` e aplica só `di`, `wait_s`, `retry_s` e
`max_tries`, mais `ip` e `port` (onde o celular achou o ar: o sensor tenta aí primeiro, confere o `di` e só
procura na rede se não responder; outro `di` sem `ip` faz procurar). Depois confirma com outro envio, em
`applied` e `applied_at`. Enquanto `applied` for diferente de `version`, o app mostra "será aplicado na
próxima vez que a porta abrir ou fechar". Um tempo de espera que chega com a porta já aberta vale nessa
mesma abertura.

O sensor também lê `settings/<id>` quando o tempo vence, antes de desligar o ar, inclusive em cada nova
tentativa e em cada conferência de 10 min: age sempre no ar e nos tempos mais recentes. Espera no máximo
`ECHOFI_FETCH_MAX_S` (15 s); sem internet ou sem resposta, desliga com os ajustes gravados. Se o tempo novo
for maior do que o já passado, dorme a diferença e busca de novo. Se a porta fechar durante a busca, não
desliga. Depois de uma mudança da porta, a leitura que vai junto do envio tem prazo de 5 s; se falhar, fica
para a próxima.

`version` evita reaplicar o que não mudou. O sensor sempre baixa o conjunto (menos de 200 bytes): pedir só
`version` antes custaria um segundo pedido quando ela muda, e o gasto está no Wi-Fi e no TLS, não nos bytes. **Publique as regras antes de gravar o firmware**: sem `applied_at` nelas, a confirmação é recusada
e o app continua mostrando o ajuste como pendente.

## O que falta do desenho

1. Primeira configuração: não dormir com o celular conectado; dormir ao concluir, em 2 min se ninguém
   conectar e no máximo em 15 min.

A janela de 300 s depois de usar a página ainda não foi encurtada.

## Não testado no aparelho

Nada disto rodou na placa. No PC, o mesmo código e a mesma configuração do mbedTLS fecharam TLS com
`identitytoolkit` e `securetoken` (cadeia conferida com a GTS Root R1). O banco (`firebaseio.com`) só
tem certificado RSA: por isso o envio oferece ECDHE-ECDSA e ECDHE-RSA. `python tools/tls_banco.py`
confere no PC o que o banco aceita. Falha no envio aparece em `cloud.err`, com o número do alerta do
servidor (`alerta 40` = nada em comum) ou o motivo da recusa do certificado (`cert 0x..`). Falta medir o
heap durante o envio, também com o Bluetooth ligado, e o gasto de pilha por evento.
