#!/usr/bin/env python3
"""The EchoFi changes to the OpenBeken sources, applied by build.sh (lean build) on a clean checkout.
One function per change; each one checks the original text it depends on, so an upstream change
stops the build instead of being silently skipped.

Usage: patch_openbeken.py <OpenBK7231T_App> <bk7238|bk7231n>
"""
import re
import sys


def cfg(s):
    s = s.replace("#define OBK_VARIANT_ESP2M_BERRY\t\t\t\t\t3",
                  "#define OBK_VARIANT_ESP2M_BERRY\t\t\t\t\t3\n#define OBK_VARIANT_ECHOFI\t\t\t\t\t\t11", 1)
    marker = "// if Tasmota DGR driver is enabled,"
    assert marker in s
    return s.replace(marker, '#include "obk_echofi.h"\n\n' + marker, 1)


def drv(s):
    s = s.replace('static driver_t g_drivers[] = {',
        'static driver_t g_drivers[] = {\n#if ENABLE_DRIVER_ECHOFI\n'
        '\t{ "EchoFi", EchoFi_Init, EchoFi_OnEverySecond, NULL, NULL, NULL, NULL, NULL, false },\n#endif', 1)
    i = s.index('#include "drv_local.h"') if '#include "drv_local.h"' in s else None
    assert i is not None
    return s.replace('#include "drv_local.h"', '#include "drv_local.h"\n#include "echofi/drv_echofi.h"', 1)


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


def home(s):
    n = s.replace("Location: /index", "Location: /echofi", 1)
    # a lista de flags sai com ENABLE_HTTP_FLAGS; a página de partida cita só a flag 12
    ln = '\thprintf255(request, "<a href=\'cfg_generic\'>Flag 12 - %s</a>", g_obk_flagNames[12]);\n'
    assert ln in n
    return n.replace(ln, "", 1)


def open_commands(s):
    # ota_exec baixa de uma URL; cmd_tool e startup_command rodam qualquer comando sem senha
    # (inclusive lfs_format). Os comandos continuam na serial.
    for name in ("ota_exec", "cmd_tool", "startup_command"):
        pat = '\tif (http_checkUrlBase(urlStr, "%s"))\n\t\treturn http_fn_%s(request);\n' % (name, name)
        assert pat in s, pat
        s = s.replace(pat, "#if !ECHOFI_LEAN_WEB\n" + pat + "#endif\n", 1)
    return s


def init_calls(s):
    # comandos tipo Tasmota/canais/eventos/repetição: scripts do OpenBeken, o sensor não usa
    for call in ("\tRepeatingEvents_Init();\n", "\ttaslike_commands_init();\n",
                 "\tCMD_InitChannelCommands();\n", "\tEventHandlers_Init();\n", "\tCMD_InitSendCommands();\n"):
        assert call in s, call
        s = s.replace(call, "#if !ECHOFI_LEAN_WEB\n" + call + "#endif\n", 1)
    return s


def early_cmds(s):
    for name in ("alias", "echo", "if", "Choice", "PWMFrequency", "IndexRefreshInterval",
                 "SetStartValue", "ota_http", "PowerSave_WFI", "ClearNoPingTime", "Disconnect"):
        pat = re.compile(r'^\tCMD_RegisterCommand\("%s", [A-Za-z_]+, NULL\);\n' % name, re.M)
        assert pat.search(s), name
        s = pat.sub(lambda m: "#if !ECHOFI_LEAN_WEB\n" + m.group(0) + "#endif\n", s, 1)
    return s


def logs(s):
    n = s.replace("#define LOGSIZE 4096", "#define LOGSIZE 1024", 1)
    n = n.replace("int g_loglevel = LOG_INFO;", "int g_loglevel = ECHOFI_LOG_LEVEL;", 1)
    return n


def lfs_inline(s):
    # LittleFS de 32 KB = 8 blocos de 4 KB. Com cache de 16 B, todo arquivo acima de 16 B ocupa um
    # bloco inteiro e a memória enche (gravar o dono falhava com erro 500). Com 512 B os arquivos
    # pequenos ficam junto do diretório. Os arquivos já gravados continuam válidos.
    a = ".cache_size = 16,"
    assert s.count(a) == 1, "our_lfs.c mudou: cache do LittleFS"
    return s.replace(a, ".cache_size = 512,", 1)


def lfs_lock(s):
    # várias tarefas gravam (1 s, HTTP, Bluetooth, ar): sem trava o LittleFS corrompe. Não muda o
    # formato gravado. lfs.h precisa da definição antes das estruturas, para lfs.c e para quem inclui.
    a = "#define LFS_H\n"
    assert s.count(a) == 1, "lfs.h mudou"
    return s.replace(a, a + "#define LFS_THREADSAFE\n", 1)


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


def sleep_check(s):
    # a porta pode mudar entre a decisão de dormir e o sono: o driver confere de novo, já com a
    # borda do despertar escolhida
    a = '\taddLogAdv(LOG_INFO, LOG_FEATURE_GENERAL, "Index map: %i, edge: %i"'
    f = s.index("void PINS_BeginDeepSleepWithPinWakeUp(")
    i = s.index(a, f)
    return s[:i] + ("#if ENABLE_DRIVER_ECHOFI\n\textern unsigned EchoFi_SleepCheck(unsigned sleep_s);\n"
                    "\twakeUpTime = EchoFi_SleepCheck(wakeUpTime);\n#endif\n") + s[i:]


def wifi_fast(s):
    # reconexão rápida (canal+BSSID+PSK guardados: sem varredura nem PBKDF2). Se o roteador
    # mudou de canal ou a senha mudou, apaga o que foi guardado e a próxima tentativa
    # conecta do jeito normal e guarda de novo.
    for case in ('\tcase WIFI_STA_DISCONNECTED:\n', '\tcase WIFI_STA_AUTH_FAILED:\n'):
        assert case in s, case
        s = s.replace(case, case + "\t\tif (CFG_HasFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT)) HAL_DisableEnhancedFastConnect();\n", 1)
    return s


def door_driver(s):
    # O OpenBeken inicia o driver DoorSensor quando há um pino do ímã. Aqui o EchoFi entra no
    # lugar dele e sobe sempre: sem pino ainda, é ele que abre o Bluetooth para configurar.
    a = re.compile(r'if \(\(PIN_FindPinIndexForRole\(IOR_DoorSensorWithDeepSleep, -1\) != -1\)[^{;]*\{\s*'
                   r'DRV_StartDriver\("DoorSensor"\);\s*\}')
    s, n = a.subn('DRV_StartDriver("EchoFi");', s)
    assert n == 1, "user_main.c mudou: início do DoorSensor"
    return s


def default_flags(s):
    a = "\tstrcpy_safe(g_cfg.mqtt_clientId, g_cfg.shortDeviceName, sizeof(g_cfg.mqtt_clientId));\n"
    assert a in s
    return s.replace(a, a + "\tCFG_SetFlag(OBK_FLAG_WIFI_ENHANCED_FAST_CONNECT, true);\n", 1)


def button_wake(s):
    # segurar o botão também acorda do deep sleep (para abrir o Bluetooth sem tirar as pilhas)
    a = "\t\tif (g_cfg.pins.roles[i] == IOR_DoorSensorWithDeepSleep\n\t\t\t|| g_cfg.pins.roles[i] == IOR_DoorSensorWithDeepSleep_NoPup\n"
    f = s.index("void PINS_BeginDeepSleepWithPinWakeUp(")
    assert s.count(a, f) == 1, "new_pins.c mudou: pinos que acordam do deep sleep"
    # também com o timer armado: o toque recomeça a espera (não se sabe quanto já passou), não cancela.
    # A borda é sempre a oposta ao nível atual, então um botão preso não acorda o sensor em seguida.
    b = "\t\t\t|| g_cfg.pins.roles[i] == IOR_Button\n"
    return s[:f] + s[f:].replace(a, a + b, 1)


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


def include_echofi_mk(root_expr):
    return lambda s: s + "\nECHOFI_ROOT := %s\n-include $(ECHOFI_ROOT)/echofi.mk\n" % root_expr


# applied in this order (some files get more than one change)
PATCHES = [
    ("src/obk_config.h", cfg),
    ("src/driver/drv_main.c", drv),
    ("src/httpserver/new_http.c", http_routes),
    ("src/httpserver/rest_interface.c", rest_routes),
    ("src/httpserver/http_fns.c", home),
    ("src/httpserver/new_http.c", open_commands),
    ("src/user_main.c", init_calls),
    ("src/cmnds/cmd_main.c", early_cmds),
    ("src/logging/logging.c", logs),
    ("src/littlefs/our_lfs.c", lfs_inline),
    ("src/littlefs/lfs.h", lfs_lock),
    ("src/littlefs/our_lfs.c", lfs_mutex),
    ("src/new_pins.c", sleep_check),
    ("src/user_main.c", wifi_fast),
    ("src/user_main.c", door_driver),
    ("src/new_cfg.c", default_flags),
    ("src/new_pins.c", button_wake),
    ("src/hal/bk7231/hal_ota_bk7231.c", signed_ota),
]


def patch(path, fn):
    s = open(path, encoding="utf-8", errors="surrogateescape").read()
    n = fn(s)
    assert n != s, "remendo não mudou nada: " + path
    open(path, "w", encoding="utf-8", errors="surrogateescape").write(n)


def main(root, chip):
    for path, fn in PATCHES:
        patch(root + "/" + path, fn)
    if chip == "bk7231n":
        patch(root + "/components.mk", include_echofi_mk("$(OBK_DIR)"))
    else:
        patch(root + "/platforms/BK723x/OpenBeken.mk", include_echofi_mk("$(OBK_DIR)/.."))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
