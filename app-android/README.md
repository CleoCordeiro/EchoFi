# App Ecofy (Android)

Configura o sensor de porta. Na primeira vez usa o Bluetooth; depois, tudo pelo Wi-Fi de casa.

| Etapa | Como fala com o sensor |
|---|---|
| Parear, enviar rede e senha do Wi-Fi (os pinos do ímã e do botão vêm prontos no firmware) | Bluetooth, [`ble-gatt.md`](../sensor-porta/docs/ble-gatt.md) |
| Tempo de espera, tentativas, ar-condicionado, chave de acesso (só se o sensor não a tiver), trocar o Wi-Fi | HTTP, `/echofi/api/*`, `/cfg_wifi_set`, `/api/lfs/echofi/` |
| Procurar os ar-condicionados | Não passa pelo sensor: o celular busca na rede (CoAP `/oic/res` e `/oic/d`, só leitura) |
| Atualizar o firmware | HTTP, `/api/ota` e `/api/reboot` |
| Dia a dia, com a conta ligada: porta, bateria, último desligamento, ar-condicionado e automação | HTTPS, só o Firebase ([`firebase.md`](../sensor-porta/docs/firebase.md)) |

## Conta

A conta vem primeiro: boas-vindas, criar conta ou entrar (e-mail e senha no Firebase Auth; o método
**E-mail/senha** precisa estar ligado no console), "Esqueci a senha" por e-mail, e então o sensor em três etapas:
Bluetooth (segue sozinho quando há um só por perto), senha do Wi-Fi (rede do celular já marcada) e ar-condicionado.
A ligação do sensor à conta acontece sozinha no fim. Na primeira entrada é preciso internet; depois o login fica salvo.
"Continuar com Google" usa o Credential Manager. Precisa do método **Google** ligado no console e do SHA-1 da chave
que assina o APK cadastrado no app Android `br.echofi.app` (os dois feitos em 27/12, com a chave de depuração
do PC do Cléo; um APK assinado por outra chave é recusado pelo Google). Quem já tem conta com senha e entra com Google fica na mesma conta (mesmo `uid`): num e-mail
@gmail.com o Firebase troca a senha pelo Google ("Esqueci a senha" cria outra); nos demais o app pede a senha uma
vez e junta os dois. Ainda não há restauração do sensor em outro celular.
O app não guarda a senha, só o token de renovação. Com o sensor acordado, o app manda a ele o dono
(`{"owner": uid}`) e anota o sensor em `usuarios/<uid>`. Depois disso, com o app na tela, a biblioteca do Firebase
avisa cada mudança (`ValueEventListener`), sem falar com o sensor; em segundo plano o app desconecta. O ar-condicionado, o tempo de espera e as tentativas são gravados em `ajustes/<id>` e o sensor aplica quando a porta mudar; Wi-Fi, chave e firmware continuam pela conexão direta, com o sensor acordado.

As telas seguem o desenho aprovado em 27/12/2026. O que o firmware ainda não faz (histórico, registro de ações,
modo férias, outros gatilhos e ações, horário) aparece como "Ainda não disponível": o app não simula dado.
A bateria vem de `battery_pct` em `/echofi/api/state`; sem o campo, aparece "—". O app controla um sensor por vez.

O app nunca liga nem desliga o ar. O botão "Testar conexão" só lê o estado dele.

## Limites

- O sensor dorme, então o app só conecta depois de segurar o botão dele por 5 segundos (fica acordado cerca de 5 minutos, mais enquanto o app é usado).
- A atualização usa o arquivo **`.rbl`** do build. O app recusa outros
  arquivos e os maiores que 679.936 bytes, porque depois disso começa a área dos ajustes (LittleFS) do BK7238.
- O programa de partida original da Tuya não parece aceitar o `.rbl`: a gravação pelos fios precisa trocá-lo também.
- O sensor não se anuncia na rede: o app tenta o último endereço e depois varre a rede do Wi-Fi.
- A conversa por Bluetooth e por HTTP não é criptografada. A senha do sensor só protege o Bluetooth.
- Android 8 ou mais novo.

## Código

Java, com as telas em HTML dentro do próprio app. As bibliotecas externas são Firebase Auth, Realtime
Database (sem Analytics) e o Credential Manager do Google, em `Cloud.java`; os valores do projeto estão no código, sem `google-services.json`.

- `app/src/main/assets/`: telas (`app.js`), desenhos (`art.js`), protocolo Bluetooth (`proto.js`), API do sensor (`device.js`), conta (`cloud.js`).
- `app/src/main/java/`: ponte com o Android (`Bridge`), Bluetooth (`Ble`), rede (`Net`), Firebase (`Cloud`).

## Compilar

Abra a pasta no Android Studio, ou use JDK 17 e Gradle 8.10:

    gradle :app:assembleDebug

O APK também sai em cada execução do GitHub Actions (`Ecofy-apk`). Cada máquina assina com a própria chave de
depuração. Para instalar um APK assinado por outra chave, é preciso desinstalar o app antes.

## Testar no PC

    make -C ../sensor-porta/host ble_sim
    node --test teste/proto.test.js
    node teste/app.test.js pasta-das-fotos    # precisa do playwright

O Bluetooth é testado contra o código do próprio firmware (`ble_sim`). O HTTP e o Firebase usam simuladores escritos para o teste.
Nenhum teste fala com aparelhos de verdade nem com o Firebase.
