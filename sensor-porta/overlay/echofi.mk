# Included by the OpenBeken build (build.sh appends the include line).
# ECHOFI_ROOT = root of the OpenBeken repository. Variant 11 = EchoFi.
ifeq ($(OBK_VARIANT),11)

MBEDTLS_DIR = $(ECHOFI_ROOT)/output/mbedtls-2.28.5
ECHOFI_DEFS = -DMBEDTLS_CONFIG_FILE='"echofi_mbedtls_config.h"'
ECHOFI_MBED = $(addprefix $(MBEDTLS_DIR)/library/, \
  aes.c asn1parse.c asn1write.c base64_mbedtls.c bignum.c cipher.c cipher_wrap.c \
  constant_time.c ctr_drbg.c ecdh.c ecdsa.c ecp.c ecp_curves.c entropy.c gcm.c \
  hmac_drbg.c md.c oid.c pem.c pk.c pk_wrap.c pkparse.c platform_util.c rsa.c \
  rsa_internal.c sha1.c sha256.c sha512.c ssl_ciphersuites.c ssl_cli.c ssl_msg.c ssl_tls.c \
  x509.c x509_crt.c)

ifeq ($(TARGET_PLATFORM),bk7231n)
# BK7231N (Tuya SDK): the SDK builds everything under src/ and uses SRC_C/CPPDEFINES/OSFLAGS
CPPDEFINES += $(ECHOFI_DEFS) -Wno-misleading-indentation
OSFLAGS += $(ECHOFI_DEFS)
INCLUDES := -I$(MBEDTLS_DIR)/include -I$(ECHOFI_ROOT)/src/driver/echofi $(INCLUDES)
SRC_C += $(ECHOFI_MBED)
endif

ifeq ($(CFG_SOC_NAME),7)
# BK7238 (beken_freertos_sdk): the OpenBeken sources are listed one by one (APP_C)
CCFLAGS += -Wno-misleading-indentation
INCLUDES := -I$(MBEDTLS_DIR)/include -I$(OBK_DIR)/driver/echofi $(INCLUDES)
APP_C += $(ECHOFI_MBED)
# with ECHOFI_BLE=0 build.sh deletes echofi_ble*: the wildcard is then empty
ECHOFI_SRC = drv_echofi.c echofi_air.c echofi_air_task.c echofi_board.c echofi_cloud_task.c echofi_config_store.c echofi_discovery.c echofi_http.c echofi_net.c echofi_cloud.c echofi_coap.c echofi_door.c echofi_fw.c echofi_hold.c echofi_json.c echofi_led.c echofi_logic.c echofi_settings.c echofi_storage.c echofi_sync.c echofi_text.c echofi_update.c \
  $(notdir $(wildcard $(ECHOFI_ROOT)/src/driver/echofi/echofi_ble*.c))
# the SDK injects -DMBEDTLS_CONFIG_FILE=tls_config.h after ours: in the mbedTLS 2.28 objects ours wins
ECHOFI_OBJS = $(foreach f,$(ECHOFI_MBED) $(ECHOFI_SRC),%/$(notdir $(basename $(f))).app.o)
$(ECHOFI_OBJS): CFLAGS += -UMBEDTLS_CONFIG_FILE $(ECHOFI_DEFS)
APP_C += $(addprefix $(OBK_DIR)/driver/echofi/, $(ECHOFI_SRC))
endif

endif
