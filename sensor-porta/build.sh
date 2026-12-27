#!/usr/bin/env bash
# Compila o firmware do sensor (OpenBeken para BK7231N).
#   ./build.sh lean [bk7238|bk7231n]   build enxuto do EchoFi (padrão): DTLS/CoAP, sem MQTT/HA/LED/energia/displays
#   ./build.sh full [bk7238|bk7231n]   OpenBeken padrão, sem mudanças, só para comparar tamanho
# Chip padrão: bk7238 (o T1-U-HL do sensor). bk7231n = CB3S, só como referência.
# Saída: sensor-porta/out/<chip>-<modo>/ (.bin, .map) e tamanho.txt.
# Chave do ar embutida (opcional, só no seu PC): ECHOFI_CERT_DIR=<pasta fora do repo com client.pem e
# client.key> ./build.sh lean. Saída em out/bk7238-lean-com-chave/: esses arquivos contêm a chave,
# NÃO publique nem anexe em lugar nenhum. Sem a variável, o firmware sai sem chave.
# Atualização assinada (docs/atualizacao-assinada.md): com sensor-porta/assinatura.pub, o firmware lean
# só aceita por Wi-Fi um .rbl assinado. Sem o arquivo, aceita qualquer um (como antes).
#   ECHOFI_SIGN_KEY=<chave privada fora do repo>  assina o .rbl no fim (gera *-assinado.rbl)
#   ECHOFI_ASSINATURA=ensaio   confere e diz o resultado, mas aplica mesmo assim (saída em ...-ensaio)
#   ECHOFI_FW_PUBKEY=<arquivo> usa outra chave pública, só para testes (saída em ...-teste)
# Precisa de: git, make, wget, python3 e, só para bk7231n em Linux de 64 bits, as
# bibliotecas de 32 bits (o compilador daquele SDK é 32-bit): apt install libc6:i386.
set -euo pipefail

MODE="${1:-lean}"
CHIP="${2:-bk7238}"
HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=pins.env
. "$HERE/pins.env"
SRC="${OBK_WORK:-$HERE/work}/OpenBK7231T_App"
OUT="$HERE/out/$CHIP-$MODE"
case "$MODE" in lean) VARIANT=11 ;; full) VARIANT=0 ;; *) echo "modo: lean|full" >&2; exit 2 ;; esac
case "$CHIP" in bk7238|bk7231n) ;; *) echo "chip: bk7238|bk7231n" >&2; exit 2 ;; esac

FW_PUB="$HERE/assinatura.pub"; [ -f "$FW_PUB" ] || FW_PUB=""
FW_TRIAL=0
case "${ECHOFI_ASSINATURA:-}" in "") ;; ensaio) FW_TRIAL=1; OUT="$OUT-ensaio" ;; *) echo "ECHOFI_ASSINATURA: ensaio" >&2; exit 2 ;; esac
if [ -n "${ECHOFI_FW_PUBKEY:-}" ]; then
  [ -f "$ECHOFI_FW_PUBKEY" ] || { echo "ECHOFI_FW_PUBKEY: arquivo não existe" >&2; exit 2; }
  FW_PUB="$(cd "$(dirname "$ECHOFI_FW_PUBKEY")" && pwd -P)/$(basename "$ECHOFI_FW_PUBKEY")"; OUT="$OUT-teste"
fi
SIGN_KEY="${ECHOFI_SIGN_KEY:-}"
if [ -n "$SIGN_KEY" ]; then
  [ -z "${CI:-}" ] || { echo "ECHOFI_SIGN_KEY: a chave de assinatura não pode ser usada na CI" >&2; exit 2; }
  [ -n "$FW_PUB" ] && [ -f "$SIGN_KEY" ] && [ "$MODE" = lean ] || { echo "ECHOFI_SIGN_KEY: precisa da chave, de assinatura.pub e do modo lean" >&2; exit 2; }
  SIGN_KEY="$(cd "$(dirname "$SIGN_KEY")" && pwd -P)/$(basename "$SIGN_KEY")"
fi

CERT_DIR="${ECHOFI_CERT_DIR:-}"
if [ -n "$CERT_DIR" ]; then
  die() { echo "ECHOFI_CERT_DIR: $*" >&2; exit 2; }
  [ "$CHIP-$MODE" = bk7238-lean ] || die "só vale para lean bk7238"
  [ -z "${CI:-}" ] || die "a chave não pode ser usada na CI"
  CERT_DIR="$(cd "$CERT_DIR" && pwd -P)"
  case "$CERT_DIR/" in "$(cd "$HERE/.." && pwd -P)"/*) die "a pasta tem de ficar fora do repositório" ;; esac
  OUT="$OUT-com-chave"
  umask 077
  # a chave fica só em $OUT: apaga o cabeçalho gerado e os intermediários, mesmo se o build falhar
  scrub() {
    rm -rf "$SRC/src/driver/echofi/echofi_cred.h" "$SRC/output/$MODE" \
      "$SRC/sdk/beken_freertos_sdk/out"
  }
  trap scrub EXIT
  trap 'exit 1' HUP INT TERM
fi

mkdir -p "$(dirname "$SRC")" "$OUT"
if [ ! -d "$SRC/.git" ]; then
  git clone --no-checkout "$OBK_REPO" "$SRC"
fi
git -C "$SRC" fetch --depth=1 origin "$OBK_COMMIT" 2>/dev/null || git -C "$SRC" fetch origin
git -C "$SRC" checkout -q --force "$OBK_COMMIT"
git -C "$SRC" clean -fdq -e output -e sdk -e libraries
git -C "$SRC" checkout -q -- src components.mk platforms
rm -f "$SRC/echofi.mk"
if [ "$CHIP" = bk7231n ] && [ -e "$SRC/sdk/OpenBK7231N/.git" ]; then
  # objetos de um build anterior (ficam ao lado dos fontes do SDK) misturam modos e
  # quebram o link: cada build parte do zero (~45 s). No bk7238 eles ficam em out/ (apagado mais abaixo).
  find "$SRC" -path '*/toolchain' -prune -o -path '*/beken_freertos_sdk' -prune -o \( -name '*.o' -o -name '*.d' \) -type f -print0 | xargs -0 -r rm -f
  git -C "$SRC/sdk/OpenBK7231N" clean -fdxq -e apps/OpenBK7231N -e platforms/bk7231n/toolchain
fi

# o SDK é um submódulo: baixa o do chip (o do BK7231N tem compilador 32-bit) e volta ao original
# antes de qualquer remendo nosso
if [ "$CHIP" = bk7231n ]; then
  GCC31="$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin"
  if ! "$GCC31/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
    git -C "$SRC" submodule update --init --depth=1 sdk/OpenBK7231N
    if ! "$GCC31/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
      echo "O compilador do SDK é 32-bit. Em Ubuntu/Debian: sudo dpkg --add-architecture i386 && sudo apt-get update && sudo apt-get install libc6:i386 libstdc++6:i386 zlib1g:i386" >&2
      exit 1
    fi
  fi
  SYSCFG="$SRC/sdk/OpenBK7231N/platforms/bk7231n/bk7231n_os/beken378/app/config/sys_config.h"
  git -C "$SRC/sdk/OpenBK7231N" checkout -q -- "${SYSCFG#$SRC/sdk/OpenBK7231N/}"
else
  SDK38="$SRC/sdk/beken_freertos_sdk"
  [ -e "$SDK38/.git" ] || git -C "$SRC" submodule update --init --depth=1 sdk/beken_freertos_sdk
  SYSCFG="$SDK38/beken378/app/config/sys_config_bk7238.h"
  git -C "$SDK38" checkout -q -- beken378/app/config/sys_config_bk7238.h beken378/app/app.c
fi

if [ "$MODE" = lean ]; then
  # 0) Bluetooth LE de configuração (docs/ble-gatt.md): ligado por padrão. ECHOFI_BLE=0 tira o BLE
  # do SDK (libera ~20 KB de RAM estática) e fica só a página Wi-Fi (sem BLE não foi testado no aparelho).
  BLE="${ECHOFI_BLE:-1}"
  if [ "$CHIP" = bk7231n ]; then
    if [ "$BLE" = 0 ]; then
      sed -i -E 's/^(#define CFG_SUPPORT_BLE[[:space:]]+)1/\10/; s/^(#define CFG_USE_BLE_PS[[:space:]]+)1/\10/' "$SYSCFG"
      grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*0' "$SYSCFG"
    else
      grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*1' "$SYSCFG"
    fi
  else
    if [ "$BLE" != 0 ]; then
      # o SDK já traz um bloco pronto (CFG_SUPPORT_BLE 1, 1 conexão), desligado por "#if 0//BTPROXY"
      sed -i 's|^#if 0//BTPROXY|#if 1//BTPROXY|' "$SYSCFG"
      grep -q '^#if 1//BTPROXY' "$SYSCFG"
      # e sobe a pilha em todo boot; aqui quem chama ble_entry() é o EchoFiBle_Start (botão)
      APPC="$SDK38/beken378/app/app.c"
      sed -i -E 's|^([[:space:]]*)ble_entry\(\);|\1/* EchoFi: ble_entry() só em EchoFiBle_Start */|' "$APPC"
      grep -q 'EchoFi: ble_entry() só em EchoFiBle_Start' "$APPC"
      if grep -qE '^[[:space:]]*ble_entry\(\);' "$APPC"; then echo "ble_entry() ainda no boot" >&2; exit 1; fi
    fi
  fi
  # 1) nossos arquivos entram em src/ (o SDK compila tudo que está em src/)
  cp "$HERE/overlay/obk_echofi.h" "$SRC/src/obk_echofi.h"
  # nível de log de partida (1 erro, 2 aviso, 3 info, 4 debug). Aviso poupa o boot:
  # a UART a 115200 leva ~0,1 s a cada 1 KB de log. Para depurar: ECHOFI_LOG_LEVEL=3 ./build.sh
  sed -i "s|^#define ECHOFI_LOG_LEVEL .*|#define ECHOFI_LOG_LEVEL ${ECHOFI_LOG_LEVEL:-2}|" "$SRC/src/obk_echofi.h"
  sed -i -E "s|^(#define ECHOFI_BLE[[:space:]]+).*|\\1$BLE|" "$SRC/src/obk_echofi.h"
  mkdir -p "$SRC/src/driver/echofi"
  cp "$HERE"/overlay/echofi/*.[ch] "$HERE/overlay/echofi_mbedtls_config.h" "$SRC/src/driver/echofi/"
  cp "$HERE/overlay/echofi.mk" "$SRC/echofi.mk"
  if [ "$BLE" = 0 ]; then rm -f "$SRC"/src/driver/echofi/echofi_ble*; fi
  rm -rf "$SRC/src/driver/echofi/web"
  cp "$HERE"/overlay/echofi/*.inc "$SRC/src/driver/echofi/"
  python3 -I "$HERE/tools/gen_fw_key.py" "$FW_PUB" "$ECHOFI_FW_LEVEL" "$FW_TRIAL" "$SRC/src/driver/echofi/echofi_fw_key.h"
  # versão e se há chave pública de verdade (sem ela, ou no ensaio, não há atualização pela internet)
  printf '/* gerado por build.sh */\n#define ECHOFI_FW_VERSION %uu\n#define ECHOFI_FW_CLOUD %d\n' \
    "$ECHOFI_FW_VERSION" "$([ -n "$FW_PUB" ] && [ "$FW_TRIAL" = 0 ] && echo 1 || echo 0)" \
    > "$SRC/src/driver/echofi/echofi_version.h"
  # sempre gerado (vazio sem ECHOFI_CERT_DIR): não sobra chave de um build anterior
  python3 -I "$HERE/tools/gen_cred.py" "$CERT_DIR" "$SRC/src/driver/echofi/echofi_cred.h"
  # a página vira um vetor de bytes em C (echofi_web.h)
  python3 -I "$HERE/tools/gen_web.py" "$HERE/overlay/echofi/web/index.html" "$SRC/src/driver/echofi/echofi_web.h"
  # arquivos do OpenBeken que só compilam com MQTT ligado (sem guarda própria); só no bk7231n, que compila tudo de src/
  if [ "$CHIP" = bk7231n ]; then
    while read -r f; do [ -n "$f" ] && rm -f "$SRC/$f"; done < "$HERE/overlay/remove-files.txt"
  fi
  # mbedTLS 2.28.5 (o bk7231n baixa sozinho; no bk7238 baixamos aqui)
  if [ ! -d "$SRC/output/mbedtls-2.28.5" ]; then
    mkdir -p "$SRC/output"
    wget -q -O "$SRC/output/mbedtls.tgz" https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.5.tar.gz
    tar -xf "$SRC/output/mbedtls.tgz" -C "$SRC/output"
    rm -f "$SRC/output/mbedtls.tgz"
    mv "$SRC/output/mbedtls-2.28.5/library/base64.c" "$SRC/output/mbedtls-2.28.5/library/base64_mbedtls.c"
  fi
  # 2) as mudanças nos arquivos do OpenBeken, uma função por remendo
  python3 -I "$HERE/tools/patch_openbeken.py" "$SRC" "$CHIP"
fi

cd "$SRC"
rm -rf "output/$MODE"
if [ "$CHIP" = bk7231n ]; then
  make -j"$(nproc)" OpenBK7231N OBK_VARIANT="$VARIANT" APP_VERSION="$MODE"
  P="output/$MODE/OpenBK7231N"
  cp "$P"_"$MODE".{bin,map,axf} "$P"_QIO_"$MODE".bin "$P"_UA_"$MODE".bin "$P"_"$MODE".rbl "$OUT/"
  QIO="$OUT/OpenBK7231N_QIO_$MODE.bin"; ELF="$OUT/OpenBK7231N_$MODE.axf"; APPBIN="$OUT/OpenBK7231N_$MODE.bin"
  SIZE="$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-size"
else
  # o make do SDK não vê mudança de CFLAGS: apaga os objetos do app para recompilar
  rm -rf "$SRC/sdk/beken_freertos_sdk/out/output" "$SRC/sdk/beken_freertos_sdk/out/app"
  make -j"$(nproc)" OpenBK7238 OBK_VARIANT="$VARIANT" APP_VERSION="$MODE"
  P="output/$MODE/OpenBK7238"
  cp "$P"_"$MODE".bin "$P"_QIO_"$MODE".bin "$P"_UA_"$MODE".bin "$P"_"$MODE".rbl "$OUT/"
  cp sdk/beken_freertos_sdk/out/bk7231_bsp.elf "$OUT/OpenBK7238_$MODE.elf"
  QIO="$OUT/OpenBK7238_QIO_$MODE.bin"; ELF="$OUT/OpenBK7238_$MODE.elf"; APPBIN="$OUT/OpenBK7238_$MODE.bin"
  SIZE="$SRC/sdk/beken_freertos_sdk/toolchain/arm-none-eabi/bin/arm-none-eabi-size"
fi
# arquivo da OTA (/ota e POST /api/ota): o bootloader só aceita o pacote RBL
RBL="${APPBIN%.bin}.rbl"
[ "$(head -c 4 "$RBL" | od -An -tx1 | tr -d ' \n')" = 52424c00 ] || { echo "$RBL não é um pacote RBL" >&2; exit 1; }
# marca da versão no fim do .rbl ("EFV1" + u32): entra na assinatura, e o sensor confere antes de
# aplicar o que baixou. O bootloader ignora (ele lê só o tamanho do cabeçalho).
if [ "$MODE" = lean ]; then
  python3 -I -c 'import struct,sys; open(sys.argv[1],"ab").write(b"EFV1"+struct.pack("<I",int(sys.argv[2])))' "$RBL" "$ECHOFI_FW_VERSION"
fi
# BK7238: a OTA começa em 0x132000 e o LittleFS em 0x1D8000; passar disso apagaria os arquivos (só o lean, que é o que usamos)
if [ "$CHIP-$MODE" = bk7238-lean ] && [ "$(wc -c < "$RBL")" -gt $((0x1D8000 - 0x132000 - 76)) ]; then
  echo "$RBL não cabe antes do LittleFS" >&2; exit 1
fi
if [ -n "$SIGN_KEY" ]; then
  python3 -I "$HERE/tools/assinar.py" assinar "$RBL" --chave "$SIGN_KEY" --publica "$FW_PUB"
fi
if [ "$MODE" = lean ]; then
  if [ -z "$FW_PUB" ]; then echo "AVISO: sem assinatura.pub, este firmware aceita QUALQUER .rbl por Wi-Fi"
  elif [ "$FW_TRIAL" = 1 ]; then echo "AVISO: ensaio, este firmware confere a assinatura mas aplica mesmo se falhar"
  else echo "atualização por Wi-Fi: só .rbl assinado"; fi
fi
"$HERE/tools/size_report.sh" "$SIZE" "$ELF" "$APPBIN" "$QIO" | tee "$OUT/tamanho.txt"
