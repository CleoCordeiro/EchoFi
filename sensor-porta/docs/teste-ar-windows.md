# Teste só-leitura do ar e simulador (Windows)

Nada aqui envia POST nem comando: o programa só faz o handshake DTLS e dois `GET` (`/oic/d` e `/power/vs/0`).

## 1. Teste de leitura do ar do escritório (PC Windows)

Usa o **mesmo código do firmware** (`overlay/echofi/echofi_air.c`), compilado no PC com o mesmo mbedTLS 2.28.5.

1. Instale o [MSYS2](https://www.msys2.org/) e, no terminal **MSYS2 MinGW64**:
   ```bash
   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake make wget tar git
   git clone https://github.com/CleoCordeiro/EchoFi.git && cd EchoFi
   git checkout claude/project-thread-jameop      # até o PR ser aprovado
   CMAKE_GENERATOR="MSYS Makefiles" sensor-porta/tools/build_mbedtls_host.sh
   cd sensor-porta/host
   P="$PWD/mbedtls-2.28.5-prefix"
   make MBEDTLS="$P" WINLIBS="-lws2_32 -ladvapi32" LDLIBS="-L$P/lib -lmbedtls -lmbedx509 -lmbedcrypto"
   ./test_coap.exe          # deve imprimir: ok
   ```
2. Descubra o IP do ar do **escritório** (di `e296de9c-34bf-e69a-6e16-e728c87fef44`) no roteador. A porta segura costuma ser 49154. Se o IP mudou, o `di` impresso avisa: o programa devolve código 2 e escreve `ATENÇÃO` se for outro aparelho (por exemplo a Suíte, 192.168.1.106).
3. Use o mesmo `client.pem`/`client.key` que o ESP32 usava (já estão na ACL do ar):
   ```bash
   ./read_air.exe 192.168.1.XXX 49154 /c/caminho/client.pem /c/caminho/client.key e296de9c-34bf-e69a-6e16-e728c87fef44
   ```
   Saída esperada:
   ```
   handshake DTLS ok (ECDHE-ECDSA-AES128-GCM-SHA256)
   GET /oic/d  -> di=e296de9c-... nome="..."
   GET /power/vs/0 -> ligado|desligado
   ```
   Se der `ATENÇÃO`, **pare**: é outro ar. Confira antes de qualquer teste futuro de comando.

Este caminho **não foi testado no Windows** (só em Linux, contra o "ar falso"); se algum passo do MSYS2 falhar, mande a mensagem de erro.

### Sem tocar no ar de verdade

`fake_air` imita o ar (mesma suíte, exige certificado de cliente) para testar o programa em bancada:
```bash
openssl ecparam -name prime256v1 -genkey -noout -out s.key
openssl req -new -x509 -key s.key -out s.pem -days 2 -subj /CN=ar -sha256
./fake_air 49154 s.pem s.key on &
./read_air 127.0.0.1 49154 client.pem client.key
```

## 2. Simulador Windows do OpenBeken

Serve para testar configuração e comandos do OpenBeken no PC (páginas web, `startDriver`, canais), **não** o DTLS: o driver `EchoFi` usa lwip e o gerador aleatório do chip, e só existe no firmware (fase 0). O DTLS no PC é o programa do item 1.

Caminho mais curto: baixe o simulador pronto nos *Releases* do [OpenBK7231T_App](https://github.com/openshwprojects/OpenBK7231T_App/releases) (arquivo `OpenBeken_Simulator*.zip`, se existir na versão) e rode o `.exe`; abra `http://localhost` (ou a porta do `.bat`). Para compilar você mesmo:

1. Visual Studio 2022 com "Desenvolvimento para desktop com C++" (toolset v143).
2. ```bat
   git clone https://github.com/openshwprojects/OpenBK7231T_App.git
   cd OpenBK7231T_App
   git checkout f1ad8fb84cb40d34bcf7d6dbd58668a925314789
   git submodule update --init --recursive libraries/berry
   git clone https://github.com/openshwprojects/obkSimulator
   xcopy /E /I obkSimulator\simulator\libs_for_simulator libs_for_simulator
   msbuild openBeken_win32_mvsc2017.vcxproj /p:Configuration=Release /p:PlatformToolset=v143
   ```
   (os mesmos passos do job "Build Simulator" do OpenBeken). O `.exe` sai em `Release\`.
3. Rode com `run_800x600_port80.bat` (ou `_port9000`, se a 80 estiver ocupada).

Não foi compilado aqui (precisa de Windows/MSVC).
