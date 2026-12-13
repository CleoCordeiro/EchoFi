idf_component_register(
    SRCS "app_main.c" "csi_capture.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi nvs_flash esp_netif esp_event lwip freertos esp_timer
)

# SSID/senha do Wi-Fi por variável de ambiente, para não precisar digitar
# (nem deixar gravado) em menuconfig/sdkconfig. Se SSID e WIFI_PASSWORD
# estiverem definidas no shell de quem roda `idf.py build`, elas têm
# prioridade sobre o que estiver em menuconfig. Sem elas, continua valendo
# o Kconfig (ver Kconfig.projbuild) como até agora.
if(DEFINED ENV{SSID} AND DEFINED ENV{WIFI_PASSWORD})
    message(STATUS "EchoFi: usando SSID/WIFI_PASSWORD do ambiente (ignorando o Kconfig)")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
        ECHOFI_WIFI_SSID_ENV="$ENV{SSID}"
        ECHOFI_WIFI_PASSWORD_ENV="$ENV{WIFI_PASSWORD}"
    )
endif()
