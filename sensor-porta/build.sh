#!/usr/bin/env bash
# Compila o firmware do sensor (OpenBeken para BK7231N).
#   ./build.sh lean [bk7238|bk7231n]   build enxuto do EchoFi (padrão): DTLS/CoAP, sem MQTT/HA/LED/energia/displays
#   ./build.sh full [bk7238|bk7231n]   OpenBeken padrão, sem mudanças, só para comparar tamanho
# Chip padrão: bk7238 (o T1-U-HL do sensor). bk7231n = CB3S, só como referência.
# Saída: sensor-porta/out/<chip>-<modo>/ (.bin, .map) e tamanho.txt.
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

mkdir -p "$(dirname "$SRC")" "$OUT"
if [ ! -d "$SRC/.git" ]; then
  git clone --no-checkout "$OBK_REPO" "$SRC"
fi
git -C "$SRC" fetch --depth=1 origin "$OBK_COMMIT" 2>/dev/null || git -C "$SRC" fetch origin
git -C "$SRC" checkout -q --force "$OBK_COMMIT"
git -C "$SRC" clean -fdq -e output -e sdk -e libraries
git -C "$SRC" checkout -q -- src components.mk platforms
rm -f "$SRC/echofi.mk"

if [ "$CHIP" = bk7231n ]; then
  if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
    git -C "$SRC" submodule update --init --depth=1 sdk/OpenBK7231N
    if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
      echo "O compilador do SDK é 32-bit. Em Ubuntu/Debian: sudo dpkg --add-architecture i386 && sudo apt-get update && sudo apt-get install libc6:i386 libstdc++6:i386 zlib1g:i386" >&2
      exit 1
    fi
  fi
fi

if [ "$MODE" = lean ]; then
  # 1) nossos arquivos entram em src/ (o SDK compila tudo que está em src/)
  cp "$HERE/overlay/obk_echofi.h" "$SRC/src/obk_echofi.h"
  mkdir -p "$SRC/src/driver/echofi"
  cp "$HERE"/overlay/echofi/*.[ch] "$HERE/overlay/echofi_mbedtls_config.h" "$SRC/src/driver/echofi/"
  cp "$HERE/overlay/echofi.mk" "$SRC/echofi.mk"
  rm -rf "$SRC/src/driver/echofi/web"
  # a página vira um vetor de bytes em C (echofi_web.h)
  python3 - "$HERE/overlay/echofi/web/index.html" "$SRC/src/driver/echofi/echofi_web.h" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w") as o:
    o.write("/* gerado por build.sh: web/index.html */\nstatic const char echofi_web[] = {\n")
    for i in range(0, len(d), 24):
        o.write(",".join(str(b) for b in d[i:i+24]) + ",\n")
    o.write("0};\nstatic const unsigned echofi_web_len = %d;\n" % len(d))
PY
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
  # 2) três remendos pequenos nos arquivos do OpenBeken
  python3 - "$SRC" "$CHIP" <<'PY'
import re, sys
root = sys.argv[1]
def patch(path, fn):
    s = open(path, encoding="utf-8", errors="surrogateescape").read()
    n = fn(s)
    assert n != s, "remendo não mudou nada: " + path
    open(path, "w", encoding="utf-8", errors="surrogateescape").write(n)

def cfg(s):
    s = s.replace("#define OBK_VARIANT_ESP2M_BERRY\t\t\t\t\t3",
                  "#define OBK_VARIANT_ESP2M_BERRY\t\t\t\t\t3\n#define OBK_VARIANT_ECHOFI\t\t\t\t\t\t11", 1)
    marker = "// if Tasmota DGR driver is enabled,"
    assert marker in s
    return s.replace(marker, '#include "obk_echofi.h"\n\n' + marker, 1)
patch(root + "/src/obk_config.h", cfg)

def drv(s):
    s = s.replace('static driver_t g_drivers[] = {',
        'static driver_t g_drivers[] = {\n#if ENABLE_DRIVER_ECHOFI\n'
        '\t{ "EchoFi", EchoFi_Init, EchoFi_OnEverySecond, NULL, NULL, NULL, NULL, NULL, false },\n#endif', 1)
    i = s.index('#include "drv_local.h"') if '#include "drv_local.h"' in s else None
    assert i is not None
    return s.replace('#include "drv_local.h"', '#include "drv_local.h"\n#include "echofi/drv_echofi.h"', 1)
patch(root + "/src/driver/drv_main.c", drv)

if sys.argv[2] == "bk7231n":
    patch(root + "/components.mk", lambda s: s + "\nECHOFI_ROOT := $(OBK_DIR)\n-include $(ECHOFI_ROOT)/echofi.mk\n")
else:
    patch(root + "/platforms/BK723x/OpenBeken.mk", lambda s: s + "\nECHOFI_ROOT := $(OBK_DIR)/..\n-include $(ECHOFI_ROOT)/echofi.mk\n")
PY
fi

cd "$SRC"
rm -rf "output/$MODE"
if [ "$CHIP" = bk7231n ]; then
  make -j"$(nproc)" OpenBK7231N OBK_VARIANT="$VARIANT" APP_VERSION="$MODE"
  P="output/$MODE/OpenBK7231N"
  cp "$P"_"$MODE".{bin,map,axf} "$P"_QIO_"$MODE".bin "$P"_UA_"$MODE".bin "$OUT/"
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
"$HERE/tools/size_report.sh" "$SIZE" "$ELF" "$APPBIN" "$QIO" | tee "$OUT/tamanho.txt"
