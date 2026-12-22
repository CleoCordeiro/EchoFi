# Modelo da porta (TensorFlow Lite int8) treinado em tools/door_model e
# copiado para firmware/model/door.tflite. Sem o arquivo o firmware compila
# do mesmo jeito, mas a decisão fica sempre "desconhecida" (nunca desliga
# o ar sem modelo).
# A página do modo de configuração (web/index.html) vai sempre embutida.
set(echofi_embed EMBED_FILES "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html")
set(echofi_has_model 0)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../model/door.tflite")
    set(echofi_embed EMBED_FILES "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
                                 "${CMAKE_CURRENT_SOURCE_DIR}/../model/door.tflite")
    set(echofi_has_model 1)
endif()

# Certificado de cliente do ar (CoAP/DTLS), gerado no PC por
# SmartThings-Local/setup_cert.py. Fica fora do git (*.pem, *.key). Sem
# ele o ar é tratado como inalcançável e nada é desligado.
set(echofi_txt "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../certs/client.pem" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../certs/client.key")
    set(echofi_txt EMBED_TXTFILES "${CMAKE_CURRENT_SOURCE_DIR}/../certs/client.pem"
                                  "${CMAKE_CURRENT_SOURCE_DIR}/../certs/client.key")
endif()

idf_component_register(
    SRCS "app_main.c" "schedule.c" "door_image.c" "door_camera.c"
         "door_detector.c" "door_nn.cc" "wifi_sta.c" "alert_audio.c"
         "setup_server.c" "air_control.c" "config.c" "config_rules.c" "portal.c" "status_led.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi nvs_flash esp_netif esp_event esp_timer esp_http_server
             esp_driver_i2s esp_driver_gpio esp_hw_support mbedtls
             esp32-camera esp-tflite-micro
    ${echofi_embed}
    ${echofi_txt}
)

if(echofi_has_model)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ECHOFI_HAS_MODEL=1)
endif()
if(echofi_txt)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ECHOFI_HAS_AIR_CERT=1)
endif()

# SSID/senha do Wi-Fi por variável de ambiente, para não precisar digitar
# (nem deixar gravado) em menuconfig/sdkconfig. Se SSID e WIFI_PASSWORD
# estiverem definidas no shell de quem roda `idf.py build`, elas têm
# prioridade sobre o que estiver em menuconfig. Sem elas, continua valendo
# o Kconfig (ver Kconfig.projbuild).
if(DEFINED ENV{SSID} AND DEFINED ENV{WIFI_PASSWORD})
    message(STATUS "EchoFi: usando SSID/WIFI_PASSWORD do ambiente (ignorando o Kconfig)")
    # Vai para um header na pasta de build (e não para -D na linha de
    # comando), para a senha não aparecer nos erros do compilador.
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/echofi_wifi_env.h"
         "#define ECHOFI_WIFI_SSID_ENV \"$ENV{SSID}\"\n#define ECHOFI_WIFI_PASSWORD_ENV \"$ENV{WIFI_PASSWORD}\"\n")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ECHOFI_HAS_WIFI_ENV=1)
endif()
