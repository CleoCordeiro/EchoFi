# Modelo da porta (TensorFlow Lite int8) treinado em tools/door_model e
# copiado para firmware/model/door.tflite. Sem o arquivo o firmware compila
# do mesmo jeito, mas a decisão fica sempre "desconhecida" (nunca desliga
# o ar sem modelo).
set(echofi_embed "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../model/door.tflite")
    set(echofi_embed EMBED_FILES "${CMAKE_CURRENT_SOURCE_DIR}/../model/door.tflite")
endif()

idf_component_register(
    SRCS "app_main.c" "schedule.c" "door_image.c" "door_camera.c"
         "door_detector.c" "door_nn.cc" "wifi_sta.c" "alert_audio.c"
         "setup_server.c" "air_control.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi nvs_flash esp_netif esp_event esp_timer esp_http_server
             esp_driver_i2s esp_driver_gpio
             esp32-camera esp-tflite-micro
    ${echofi_embed}
)

if(echofi_embed)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ECHOFI_HAS_MODEL=1)
endif()

# SSID/senha do Wi-Fi por variável de ambiente, para não precisar digitar
# (nem deixar gravado) em menuconfig/sdkconfig. Se SSID e WIFI_PASSWORD
# estiverem definidas no shell de quem roda `idf.py build`, elas têm
# prioridade sobre o que estiver em menuconfig. Sem elas, continua valendo
# o Kconfig (ver Kconfig.projbuild).
if(DEFINED ENV{SSID} AND DEFINED ENV{WIFI_PASSWORD})
    message(STATUS "EchoFi: usando SSID/WIFI_PASSWORD do ambiente (ignorando o Kconfig)")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        ECHOFI_WIFI_SSID_ENV="$ENV{SSID}"
        ECHOFI_WIFI_PASSWORD_ENV="$ENV{WIFI_PASSWORD}"
    )
endif()
