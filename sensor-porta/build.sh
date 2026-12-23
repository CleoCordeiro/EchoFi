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
# objetos de um build anterior (ficam ao lado dos fontes do SDK) misturam modos e
# quebram o link: cada build parte do zero (~45 s)
find "$SRC" -path '*/toolchain' -prune -o \( -name '*.o' -o -name '*.d' \) -type f -print0 | xargs -0 -r rm -f
git -C "$SRC/sdk/OpenBK7231N" clean -fdxq -e apps/OpenBK7231N -e platforms/bk7231n/toolchain

if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
  git -C "$SRC" submodule update --init --depth=1 sdk/OpenBK7231N
  if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
    echo "O compilador do SDK é 32-bit. Em Ubuntu/Debian: sudo dpkg --add-architecture i386 && sudo apt-get update && sudo apt-get install libc6:i386 libstdc++6:i386 zlib1g:i386" >&2
    exit 1
  fi
fi

# o SDK é um submódulo: volta ao original antes de qualquer remendo nosso
SYSCFG="$SRC/sdk/OpenBK7231N/platforms/bk7231n/bk7231n_os/beken378/app/config/sys_config.h"
git -C "$SRC/sdk/OpenBK7231N" checkout -q -- "${SYSCFG#$SRC/sdk/OpenBK7231N/}"

if [ "$MODE" = lean ]; then
  # 0) Bluetooth LE de configuração (docs/ble-gatt.md): ligado por padrão. ECHOFI_BLE=0 tira o BLE
  # do SDK (libera ~20 KB de RAM estática) e fica só a página Wi-Fi. Nenhum dos dois foi testado no aparelho.
  BLE="${ECHOFI_BLE:-1}"
  if [ "$BLE" = 0 ]; then
    sed -i -E 's/^(#define CFG_SUPPORT_BLE[[:space:]]+)1/\10/; s/^(#define CFG_USE_BLE_PS[[:space:]]+)1/\10/' "$SYSCFG"
    grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*0' "$SYSCFG"
  else
    grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*1' "$SYSCFG"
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

def http_routes(s):
    # rotas que ficam: Wi-Fi, pinos, comando, comando de partida, OTA
    for pat in ('\tif (http_checkUrlBase(urlStr, "testmsg"))\n\t\treturn http_fn_testmsg(request);\n',
                '\tif (http_checkUrlBase(urlStr, "index"))\n\t\treturn http_fn_index(request);\n',
                '\tif (http_checkUrlBase(urlStr, "about"))\n\t\treturn http_fn_about(request);\n',
                '\tif (http_checkUrlBase(urlStr, "cfg_loglevel_set"))\n\t\treturn http_fn_cfg_loglevel_set(request);\n',
                '\tif (http_checkUrlBase(urlStr, "cfg"))\n\t\treturn http_fn_cfg(request);\n',
                '\tif (http_checkUrlBase(urlStr, "cm"))\n\t\treturn http_fn_cm(request);\n'):
        assert pat in s, pat
        s = s.replace(pat, "#if !ECHOFI_LEAN_WEB\n" + pat + "#endif\n", 1)
    return s
patch(root + "/src/httpserver/new_http.c", http_routes)

def rest_routes(s):
    # fica: GET/POST api/lfs/ (certificado), POST api/ota e api/reboot. O resto da API sai.
    def wrap(s, start, nth=0):
        i = -1
        for _ in range(nth + 1):
            i = s.index(start, i + 1)
        j = s.index("\n\t}\n", i) + len("\n\t}\n")
        return s[:i] + "#if !ECHOFI_LEAN_WEB\n" + s[i:j] + "#endif\n" + s[j:]
    g = s.index("static int http_rest_get(http_request_t* request) {")
    q = s.index("static int http_rest_post(http_request_t* request) {")
    head, mid, tail = s[:g], s[g:q], s[q:]
    for k in ("api/channels", "api/pins", "api/channelTypes", "api/logconfig"):
        mid = wrap(mid, '\tif (!strcmp(request->url, "%s")) {' % k)
        tail = wrap(tail, '\tif (!strcmp(request->url, "%s")) {' % k)
    mid = wrap(mid, '\tif (!strncmp(request->url, "api/seriallog", 13)) {')
    mid = wrap(mid, '\tif (!strcmp(request->url, "api/fsblock")) {')
    mid = wrap(mid, '\tif (!strncmp(request->url, "api/run/", 8)) {')
    mid = wrap(mid, '\tif (!strncmp(request->url, "api/del/", 8)) {')
    mid = wrap(mid, '\tif (!strcmp(request->url, "api/info")) {')
    mid = wrap(mid, '\tif (!strncmp(request->url, "api/flash/", 10)) {')
    tail = wrap(tail, '\tif (!strncmp(request->url, "api/flash/", 10)) {')
    tail = wrap(tail, '\tif (!strcmp(request->url, "api/cmnd")) {')
    tail = wrap(tail, '\tif (!strcmp(request->url, "api/fsblock")) {')
    return head + mid + tail
patch(root + "/src/httpserver/rest_interface.c", rest_routes)

def home(s):
    n = s.replace("Location: /index", "Location: /echofi", 1)
    # a lista de flags sai com ENABLE_HTTP_FLAGS; a página de partida cita só a flag 12
    ln = '\thprintf255(request, "<a href=\'cfg_generic\'>Flag 12 - %s</a>", g_obk_flagNames[12]);\n'
    assert ln in n
    return n.replace(ln, "", 1)
patch(root + "/src/httpserver/http_fns.c", home)

def routes2(s):
    pat = '\tif (http_checkUrlBase(urlStr, "ota_exec"))\n\t\treturn http_fn_ota_exec(request);\n'
    assert pat in s
    return s.replace(pat, "#if !ECHOFI_LEAN_WEB\n" + pat + "#endif\n", 1)
patch(root + "/src/httpserver/new_http.c", routes2)

def init_calls(s):
    # comandos tipo Tasmota/canais/eventos/repetição: scripts do OpenBeken, o sensor não usa
    for call in ("\tRepeatingEvents_Init();\n", "\ttaslike_commands_init();\n",
                 "\tCMD_InitChannelCommands();\n", "\tEventHandlers_Init();\n", "\tCMD_InitSendCommands();\n"):
        assert call in s, call
        s = s.replace(call, "#if !ECHOFI_LEAN_WEB\n" + call + "#endif\n", 1)
    return s
patch(root + "/src/user_main.c", init_calls)

def early_cmds(s):
    import re
    for name in ("alias", "echo", "if", "Choice", "PWMFrequency", "IndexRefreshInterval",
                 "SetStartValue", "ota_http", "PowerSave_WFI", "ClearNoPingTime", "Disconnect"):
        pat = re.compile(r'^\tCMD_RegisterCommand\("%s", [A-Za-z_]+, NULL\);\n' % name, re.M)
        assert pat.search(s), name
        s = pat.sub(lambda m: "#if !ECHOFI_LEAN_WEB\n" + m.group(0) + "#endif\n", s, 1)
    return s
patch(root + "/src/cmnds/cmd_main.c", early_cmds)

def logs(s):
    n = s.replace("#define LOGSIZE 4096", "#define LOGSIZE 1024", 1)
    n = n.replace("int g_loglevel = LOG_INFO;", "int g_loglevel = ECHOFI_LOG_LEVEL;", 1)
    return n
patch(root + "/src/logging/logging.c", logs)

def wifi_fast(s):
    # reconexão rápida (canal+BSSID+PSK guardados: sem varredura nem PBKDF2). Se o roteador
    # mudou de canal ou a senha mudou, apaga o que foi guardado e a próxima tentativa
    # conecta do jeito normal e guarda de novo.
    for case in ('\tcase WIFI_STA_DISCONNECTED:\n', '\tcase WIFI_STA_AUTH_FAILED:\n'):
        assert case in s, case
        s = s.replace(case, case + "\t\tif (CFG_HasFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT)) HAL_DisableEnhancedFastConnect();\n", 1)
    return s
patch(root + "/src/user_main.c", wifi_fast)

def default_flags(s):
    a = "\tstrcpy_safe(g_cfg.mqtt_clientId, g_cfg.shortDeviceName, sizeof(g_cfg.mqtt_clientId));\n"
    assert a in s
    return s.replace(a, a + "\tCFG_SetFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT, true);\n", 1)
patch(root + "/src/new_cfg.c", default_flags)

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
