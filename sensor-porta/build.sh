#!/usr/bin/env bash
# Compila o firmware do sensor (OpenBeken para BK7231N).
#   ./build.sh lean   build enxuto do EchoFi (padrão): DTLS/CoAP, sem MQTT/HA/LED/energia/displays
#   ./build.sh full   OpenBeken padrão, sem mudanças, só para comparar tamanho
# Saída: sensor-porta/out/<modo>/ (.bin, .map) e out/<modo>/tamanho.txt.
# Precisa de: git, make, wget, python3 e, em Linux x86_64 de 64 bits, as
# bibliotecas de 32 bits (o compilador do SDK é 32-bit): apt install libc6:i386.
set -euo pipefail

MODE="${1:-lean}"
HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck source=pins.env
. "$HERE/pins.env"
SRC="${OBK_WORK:-$HERE/work}/OpenBK7231T_App"
OUT="$HERE/out/$MODE"
case "$MODE" in lean) VARIANT=11 ;; full) VARIANT=0 ;; *) echo "modo: lean|full" >&2; exit 2 ;; esac

mkdir -p "$(dirname "$SRC")" "$OUT"
if [ ! -d "$SRC/.git" ]; then
  git clone --no-checkout "$OBK_REPO" "$SRC"
fi
git -C "$SRC" fetch --depth=1 origin "$OBK_COMMIT" 2>/dev/null || git -C "$SRC" fetch origin
git -C "$SRC" checkout -q --force "$OBK_COMMIT"
git -C "$SRC" clean -fdq -e output -e sdk -e libraries
git -C "$SRC" checkout -q -- src components.mk

if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
  git -C "$SRC" submodule update --init --depth=1 sdk/OpenBK7231N
  if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
    echo "O compilador do SDK é 32-bit. Em Ubuntu/Debian: sudo dpkg --add-architecture i386 && sudo apt-get update && sudo apt-get install libc6:i386 libstdc++6:i386 zlib1g:i386" >&2
    exit 1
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
  # arquivos do OpenBeken que só compilam com MQTT ligado (sem guarda própria)
  while read -r f; do [ -n "$f" ] && rm -f "$SRC/$f"; done < "$HERE/overlay/remove-files.txt"
  # 2) três remendos pequenos nos arquivos do OpenBeken
  python3 - "$SRC" <<'PY'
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

def comp(s):
    return s + "\n-include $(OBK_DIR)/echofi.mk\n"
patch(root + "/components.mk", comp)
PY
fi

cd "$SRC"
rm -rf "output/$MODE"
make -j"$(nproc)" OpenBK7231N OBK_VARIANT="$VARIANT" APP_VERSION="$MODE"

cp "output/$MODE/OpenBK7231N_$MODE".{bin,map,axf} "output/$MODE/OpenBK7231N_QIO_$MODE.bin" "output/$MODE/OpenBK7231N_UA_$MODE.bin" "$OUT/"
"$HERE/tools/size_report.sh" "$OUT/OpenBK7231N_$MODE.axf" "$OUT/OpenBK7231N_$MODE.map" "$OUT/OpenBK7231N_QIO_$MODE.bin" | tee "$OUT/tamanho.txt"
