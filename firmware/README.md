# Firmware EchoFi

Projeto ESP-IDF para a **Freenove ESP32-WROVER CAM** (ESP32-D0WD-V3, 4 MB de
flash, 8 MB de PSRAM, câmera OV3660). Detecta porta aberta com câmera + rede
neural e desliga o ar quando a porta fica aberta, dormindo (deep sleep)
entre as verificações.

## Ciclo

1. A cada 10 min (`ECHOFI_CHECK_INTERVAL_S`) a placa acorda.
2. Das 1h às 6h (`ECHOFI_QUIET_START_H`/`END_H`) ela dorme direto até as 6h.
3. Conecta no Wi-Fi e pergunta ao ar (controle local CoAP/DTLS) se está ligado. Desligado: dorme 10 min.
4. Ligado: foto da porta e a rede decide. Fechada: dorme 10 min.
5. Aberta: toca o aviso no alto-falante, dorme 3 min (`ECHOFI_RECHECK_DELAY_S`) e tira nova foto. Ainda aberta: desliga o ar. Senão volta ao ciclo de 10 min.

Só desliga o ar com a rede segura (`ECHOFI_OPEN_THRESHOLD_PCT`, padrão 80%).
Foto escura demais (sem LED IR, no escuro a porta não aparece), rede em
dúvida, sem modelo ou ar inalcançável: nada é desligado.

## Pré-requisitos

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/get-started/index.html) v5.4 ou mais novo.
- Acesso à internet no primeiro build (baixa `esp32-camera` e `esp-tflite-micro` do Component Registry).

## Compilar e gravar

```bash
cd firmware
idf.py set-target esp32
export SSID="minharede" WIFI_PASSWORD="minhasenha"   # PowerShell: $env:SSID = "..."
idf.py build
idf.py flash monitor        # sem -p ele acha a porta; ou -p COM4
```

Sem cartão SD: o leitor nunca é inicializado. O sensor é colocado em
standby antes de cada sono (a Freenove não liga o pino PWDN).

## Modelo da IA

Sem `firmware/model/door.tflite` o firmware compila e roda, mas a decisão é
sempre "desconhecida". Veja `../tools/README.md` para tirar as fotos e
treinar. O modelo é embutido no próximo `idf.py build`.

## Alto-falante (MAX98357A)

BCLK GPIO13, LRC GPIO15, DIN GPIO14 (livres por não haver cartão SD;
mudam no menuconfig). Volume e quantidade de bipes também.

## Testes no PC

`test_host/run.sh` testa (com gcc, sem ESP-IDF) o pré-processamento da foto,
a regra de decisão e as regras de horário.

## Controle local do ar

`main/air_control.c` fala CoAP sobre DTLS 1.2 direto com o ar (sem nuvem):
`GET`/`POST /power/vs/0` com CBOR `{"x.com.samsung.da.power": "On"|"Off"}`.
Precisa do certificado de cliente que o ar já aceita (gerado no PC por
`SmartThings-Local/setup_cert.py`): copie `client.pem` e `client.key` (a
chave RSA, a do `client_fullchain.pem` é igual ao `client.pem`) para
`firmware/certs/`. Eles ficam fora do git. Sem eles o ar é tratado como
inalcançável e nada é desligado. O IP e a porta (49154) estão no menuconfig;
a porta pode mudar quando o ar reinicia.

## Configuração pela página (botão BOOT)

Segure o botão **BOOT** (GPIO0) por 5 s com a placa dormindo ou acordada. Ela
toca um bipe e sobe a rede Wi-Fi **EchoFi-Config** (aberta; senha opcional em
`ECHOFI_AP_PASSWORD`), junto com uma conexão ao Wi-Fi de casa (modo AP+STA).
A página fica em **http://192.168.4.1/** (fonte: `main/web/index.html`,
embutida no firmware, sem internet):

- **Área da porta:** foto ao vivo, caixa arrastável com cantos e campos em %.
- **Wi-Fi da casa:** busca de redes 2,4 GHz, escolha, senha, "Conectar e
  testar" (mostra IP e sinal) e "Outra rede" para rede oculta.
- **Ar-condicionado:** busca ares na rede (descoberta OCF) e grava o `di`
  escolhido. Precisa do Wi-Fi de casa conectado. Os nomes (Suíte, Quarto,
  Escritório, Lavadora) vêm da tabela `KNOWN` no topo do script da página.
- **Horários e intervalos**, **Aviso sonoro** (volume + teste) e **Salvar e
  reiniciar** (grava na NVS, vale sobre o menuconfig).

Sem uso por 5 min (`ECHOFI_PORTAL_IDLE_S`) o AP desliga sozinho. Para a
sessão não cair, a página manda um sinal quando você mexe nela; a foto ao
vivo sozinha não conta. A senha de Wi-Fi em branco mantém a atual.

Como funciona: antes do deep sleep a placa liga o despertar por GPIO0 baixo
(ext0), além do timer. Se o botão for solto antes de 5 s ela dorme o que
faltava para o horário já marcado. Segurar BOOT *ao ligar/reiniciar* entra no
modo de download do chip (é do hardware); só aperte com a placa dormindo ou
já ligada.

## Pendências

- Ainda não testado na placa: confirmar que acordar do deep sleep com GPIO0
  baixo não cai no modo de download (o esperado é que não, pois o
  strapping só é lido em reset de energia/CHIP_PU).
- AP+STA: ao conectar no roteador, o AP da placa muda para o canal dele e o
  celular pode cair por um instante (a página tenta de novo por até 40 s).

- O controle do ar foi escrito a partir das leituras feitas no ar do quarto
  (`/power/vs/0` responde 2.05), mas o **comando de desligar ainda não foi
  testado** e a redescoberta automática da porta não existe.
- Este código ainda não foi compilado com o ESP-IDF real nem rodou na placa.
