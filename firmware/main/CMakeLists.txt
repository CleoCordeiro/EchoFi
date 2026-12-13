idf_component_register(
    SRCS "app_main.c" "csi_capture.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi nvs_flash esp_netif esp_event lwip freertos esp_timer
)
