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

if [ "$CHIP" = bk7231n ]; then
  if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
    git -C "$SRC" submodule update --init --depth=1 sdk/OpenBK7231N
    if ! "$SRC/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-gcc" --version >/dev/null 2>&1; then
      echo "O compilador do SDK é 32-bit. Em Ubuntu/Debian: sudo dpkg --add-architecture i386 && sudo apt-get update && sudo apt-get install libc6:i386 libstdc++6:i386 zlib1g:i386" >&2
      exit 1
    fi
  fi
fi

if [ "$CHIP" = bk7231n ]; then
  # o SDK é um submódulo: volta ao original antes de qualquer remendo nosso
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
  # do SDK (libera ~20 KB de RAM estática) e fica só a página Wi-Fi. Nenhum dos dois foi testado no aparelho.
  if [ "$CHIP" = bk7231n ]; then
    BLE="${ECHOFI_BLE:-1}"
    if [ "$BLE" = 0 ]; then
      sed -i -E 's/^(#define CFG_SUPPORT_BLE[[:space:]]+)1/\10/; s/^(#define CFG_USE_BLE_PS[[:space:]]+)1/\10/' "$SYSCFG"
      grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*0' "$SYSCFG"
    else
      grep -q '^#define CFG_SUPPORT_BLE[[:space:]]*1' "$SYSCFG"
    fi
  else
    BLE="${ECHOFI_BLE:-1}"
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
  # sempre gerado (vazio sem ECHOFI_CERT_DIR): não sobra chave de um build anterior
  python3 -I "$HERE/tools/gen_cred.py" "$CERT_DIR" "$SRC/src/driver/echofi/echofi_cred.h"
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
    # fica: GET/POST api/lfs/ (só os arquivos da lista do EchoFi), POST api/ota e api/reboot.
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
    # a rota de arquivos do OpenBeken entrega a chave do ar sem senha: passa pela lista do driver
    for name, part, write in (("http_rest_get_lfs_file", "mid", 0), ("http_rest_post_lfs_file", "tail", 1)):
        old = "\t\treturn %s(request);\n" % name
        new = ("#if ECHOFI_LEAN_WEB\n\t\textern int EchoFi_FileRequest(http_request_t *r, int write);\n"
               "\t\treturn EchoFi_FileRequest(request, %d);\n#else\n%s#endif\n" % (write, old))
        block = mid if part == "mid" else tail
        assert block.count(old) == 1, name
        if part == "mid": mid = mid.replace(old, new, 1)
        else: tail = tail.replace(old, new, 1)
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
    # ota_exec baixa de uma URL; cmd_tool e startup_command rodam qualquer comando sem senha
    # (inclusive lfs_format). Os comandos continuam na serial.
    for name in ("ota_exec", "cmd_tool", "startup_command"):
        pat = '\tif (http_checkUrlBase(urlStr, "%s"))\n\t\treturn http_fn_%s(request);\n' % (name, name)
        assert pat in s, pat
        s = s.replace(pat, "#if !ECHOFI_LEAN_WEB\n" + pat + "#endif\n", 1)
    return s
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

def lfs_inline(s):
    # LittleFS de 32 KB = 8 blocos de 4 KB. Com cache de 16 B, todo arquivo acima de 16 B ocupa um
    # bloco inteiro e a memória enche (gravar o dono falhava com erro 500). Com 512 B os arquivos
    # pequenos ficam junto do diretório. Os arquivos já gravados continuam válidos.
    a = ".cache_size = 16,"
    assert s.count(a) == 1, "our_lfs.c mudou: cache do LittleFS"
    return s.replace(a, ".cache_size = 512,", 1)
patch(root + "/src/littlefs/our_lfs.c", lfs_inline)

def lfs_lock(s):
    # várias tarefas gravam (1 s, HTTP, Bluetooth, ar): sem trava o LittleFS corrompe. Não muda o
    # formato gravado. lfs.h precisa da definição antes das estruturas, para lfs.c e para quem inclui.
    a = "#define LFS_H\n"
    assert s.count(a) == 1, "lfs.h mudou"
    return s.replace(a, a + "#define LFS_THREADSAFE\n", 1)
patch(root + "/src/littlefs/lfs.h", lfs_lock)

def lfs_mutex(s):
    a = "// configuration of the filesystem is provided by this struct\n"
    assert s.count(a) == 1
    s = s.replace(a, "#if PLATFORM_BEKEN\n#include \"semphr.h\"\n"
        "static SemaphoreHandle_t g_lfs_lock;\n"
        "static int lfs_diskio_lock(const struct lfs_config *c) { xSemaphoreTake(g_lfs_lock, portMAX_DELAY); return 0; }\n"
        "static int lfs_diskio_unlock(const struct lfs_config *c) { xSemaphoreGive(g_lfs_lock); return 0; }\n"
        "#endif\n\n" + a, 1)
    a = "#if PLATFORM_REALTEK_NEW || PLATFORM_BL_NEW\n    .lock = lfs_diskio_lock,"
    assert s.count(a) == 1
    s = s.replace(a, a.replace("PLATFORM_BL_NEW", "PLATFORM_BL_NEW || PLATFORM_BEKEN"), 1)
    a = "        int err = lfs_mount(&lfs, &cfg);\n"
    assert s.count(a) == 1
    return s.replace(a, "#if PLATFORM_BEKEN\n        if (!g_lfs_lock) g_lfs_lock = xSemaphoreCreateMutex();\n#endif\n" + a, 1)
patch(root + "/src/littlefs/our_lfs.c", lfs_mutex)

def sleep_check(s):
    # a porta pode mudar entre a decisão de dormir e o sono: o driver confere de novo, já com a
    # borda do despertar escolhida
    a = '\taddLogAdv(LOG_INFO, LOG_FEATURE_GENERAL, "Index map: %i, edge: %i"'
    f = s.index("void PINS_BeginDeepSleepWithPinWakeUp(")
    i = s.index(a, f)
    return s[:i] + ("#if ENABLE_DRIVER_ECHOFI\n\textern unsigned EchoFi_SleepCheck(unsigned sleep_s);\n"
                    "\twakeUpTime = EchoFi_SleepCheck(wakeUpTime);\n#endif\n") + s[i:]
patch(root + "/src/new_pins.c", sleep_check)

def wifi_fast(s):
    # reconexão rápida (canal+BSSID+PSK guardados: sem varredura nem PBKDF2). Se o roteador
    # mudou de canal ou a senha mudou, apaga o que foi guardado e a próxima tentativa
    # conecta do jeito normal e guarda de novo.
    for case in ('\tcase WIFI_STA_DISCONNECTED:\n', '\tcase WIFI_STA_AUTH_FAILED:\n'):
        assert case in s, case
        s = s.replace(case, case + "\t\tif (CFG_HasFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT)) HAL_DisableEnhancedFastConnect();\n", 1)
    return s
patch(root + "/src/user_main.c", wifi_fast)

def door_driver(s):
    # O OpenBeken inicia o driver DoorSensor quando há um pino do ímã. Aqui o EchoFi entra no
    # lugar dele e sobe sempre: sem pino ainda, é ele que abre o Bluetooth para configurar.
    a = re.compile(r'if \(\(PIN_FindPinIndexForRole\(IOR_DoorSensorWithDeepSleep, -1\) != -1\)[^{;]*\{\s*'
                   r'DRV_StartDriver\("DoorSensor"\);\s*\}')
    s, n = a.subn('DRV_StartDriver("EchoFi");', s)
    assert n == 1, "user_main.c mudou: início do DoorSensor"
    return s
patch(root + "/src/user_main.c", door_driver)

def default_flags(s):
    a = "\tstrcpy_safe(g_cfg.mqtt_clientId, g_cfg.shortDeviceName, sizeof(g_cfg.mqtt_clientId));\n"
    assert a in s
    return s.replace(a, a + "\tCFG_SetFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT, true);\n", 1)
patch(root + "/src/new_cfg.c", default_flags)

def button_wake(s):
    # segurar o botão também acorda do deep sleep (para abrir o Bluetooth sem tirar as pilhas)
    a = "\t\tif (g_cfg.pins.roles[i] == IOR_DoorSensorWithDeepSleep\n\t\t\t|| g_cfg.pins.roles[i] == IOR_DoorSensorWithDeepSleep_NoPup\n"
    f = s.index("void PINS_BeginDeepSleepWithPinWakeUp(")
    assert s.count(a, f) == 1, "new_pins.c mudou: pinos que acordam do deep sleep"
    # também com o timer armado: o toque recomeça a espera (não se sabe quanto já passou), não cancela.
    # A borda é sempre a oposta ao nível atual, então um botão preso não acorda o sensor em seguida.
    b = "\t\t\t|| g_cfg.pins.roles[i] == IOR_Button\n"
    return s[:f] + s[f:].replace(a, a + b, 1)
patch(root + "/src/new_pins.c", button_wake)

def signed_ota(s):
    # toda gravação de OTA passa pela conferência de assinatura (echofi_ota_hal.inc)
    decl = "static void store_sector(unsigned int addr, unsigned char *data);\n"
    assert s.count(decl) == 1
    s = s.replace(decl, "", 1)
    buf = "static unsigned char *sector = (void *)0;\n"
    assert s.count(buf) == 1
    s = s.replace(buf, "", 1)
    a = s.index("int init_ota(unsigned int startaddr){")
    b = s.index("httprequest_t httprequest;")
    assert a < b
    s = s[:a] + ('#include "../../littlefs/our_lfs.h"\n'
                '#include "../../driver/echofi/echofi_fw_key.h"\n'
                '#include "../../driver/echofi/echofi_ota_hal.inc"\n\n') + s[b:]
    c = s.index("int http_rest_post_flash(http_request_t* request, int startaddr, int maxaddr)")
    tail = s[c:]
    # tem de ser a última função do arquivo
    assert tail.count("\n}\n") == 1 and tail.rstrip().endswith("}")
    s = s[:c] + '#include "../../driver/echofi/echofi_ota_post.inc"\n'
    # nenhuma outra escrita de flash pode sobrar fora da conferência
    assert "flash_write(" not in s.replace("extern UINT32 flash_write(", "")
    return s
patch(root + "/src/hal/bk7231/hal_ota_bk7231.c", signed_ota)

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
