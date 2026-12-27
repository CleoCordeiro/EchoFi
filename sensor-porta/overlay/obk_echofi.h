/* Lean EchoFi build (OBK_VARIANT 11) for BK7238 and BK7231N. Included at the end of obk_config.h by
 * build.sh. Keeps only what the door sensor uses: Wi-Fi, the configuration HTTP server, LittleFS
 * (air conditioner certificate) and our EchoFi driver (DTLS/CoAP). Left out: MQTT, Home Assistant,
 * LED bulbs, energy meter, displays, IR, sensors, TuyaMCU, scripts, SSDP/mDNS/WeMo/Hue/DDP. */
#ifndef OBK_ECHOFI_H
#define OBK_ECHOFI_H

#if OBK_VARIANT == OBK_VARIANT_ECHOFI

#define ENABLE_DRIVER_ECHOFI					1
#define ECHOFI_DTLS								1
/* Configuration Bluetooth LE (build.sh adjusts it; 0 = no BLE, only the Wi-Fi page) */
#define ECHOFI_BLE								1

#undef ENABLE_MQTT
#undef ENABLE_HA_DISCOVERY
#undef ENABLE_HTTP_MQTT
#undef ENABLE_TASMOTADEVICEGROUPS
#undef ENABLE_HTTP_DGR
#undef ENABLE_NTP
#undef ENABLE_TIME_SUNRISE_SUNSET
#undef ENABLE_LED_BASIC
#undef ENABLE_DRIVER_LED
#undef ENABLE_DRIVER_BL0937
#undef ENABLE_DRIVER_BL0942
#undef ENABLE_DRIVER_BL0942SPI
#undef ENABLE_DRIVER_BL0939SPI
#undef ENABLE_DRIVER_CSE7766
#undef ENABLE_BL_SHARED
#undef ENABLE_DRIVER_BRIDGE
#undef ENABLE_DRIVER_TUYAMCU
#undef ENABLE_DRIVER_SHUTTERS
#undef ENABLE_DRIVER_HTTPBUTTONS
#undef ENABLE_I2C
#undef ENABLE_CALENDAR_EVENTS
#undef ENABLE_ADVANCED_CHANNELTYPES_DISCOVERY
#undef ENABLE_DRIVER_BATTERY
#undef ENABLE_DRIVER_SM16703P
#undef ENABLE_DRIVER_PIXELANIM
#undef ENABLE_DRIVER_SM15155E
#undef ENABLE_DRIVER_WEMO
#undef ENABLE_DRIVER_HUE
#undef ENABLE_DRIVER_DHT
#undef ENABLE_DRIVER_AHT2X
#undef ENABLE_DRIVER_DDP
#undef ENABLE_DRIVER_SSDP
#undef ENABLE_DRIVER_MDNS
#undef ENABLE_DRIVER_IR
#undef ENABLE_DRIVER_RC
#undef ENABLE_DRIVER_DS1820
#undef ENABLE_DRIVER_CHT83XX
#undef ENABLE_DRIVER_KP18058
#undef ENABLE_DRIVER_ADCSMOOTHER
#undef ENABLE_DRIVER_IR_PROXY
#undef ENABLE_DRIVER_IRREMOTEESP
#undef ENABLE_DRIVER_TINYIR_NEC
#undef ENABLE_OBK_SCRIPTING
#undef ENABLE_OBK_BERRY
#undef ENABLE_TASMOTA_JSON
#undef ENABLE_EXPAND_CONSTANT
/* OpenBeken pages the sensor doesn't use (configuration is /echofi) */
#undef ENABLE_HTTP_IP
#undef ENABLE_HTTP_WEBAPP
#undef ENABLE_HTTP_NAMES
#undef ENABLE_HTTP_MAC
#undef ENABLE_HTTP_FLAGS
#undef ENABLE_HTTP_PING
#undef ENABLE_PING_WATCHDOG
#undef ENABLE_HTTP_OVERRIDE /* would serve any LittleFS file by URL */
/* build.sh uses this to remove OpenBeken HTTP/REST routes */
#define ECHOFI_LEAN_WEB							1
#define ECHOFI_LOG_LEVEL 2

#endif
#endif
