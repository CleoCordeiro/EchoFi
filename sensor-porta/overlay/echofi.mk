# Incluído por components.mk (o build.sh acrescenta a linha). Só BK7231N.
ifeq ($(OBK_VARIANT),11)
ifeq ($(TARGET_PLATFORM),bk7231n)

MBEDTLS_DIR = $(TOP_DIR)/apps/$(APP_BIN_NAME)/output/mbedtls-2.28.5
ECHOFI_DEFS += -DMBEDTLS_CONFIG_FILE='"echofi_mbedtls_config.h"'
CPPDEFINES += $(ECHOFI_DEFS) -Wno-misleading-indentation
OSFLAGS += $(ECHOFI_DEFS)
INCLUDES := -I$(MBEDTLS_DIR)/include -I$(OBK_DIR)/src/driver/echofi $(INCLUDES)

SRC_C += $(addprefix $(MBEDTLS_DIR)/library/, \
  aes.c asn1parse.c asn1write.c base64_mbedtls.c bignum.c cipher.c cipher_wrap.c \
  constant_time.c ctr_drbg.c ecdh.c ecdsa.c ecp.c ecp_curves.c entropy.c gcm.c \
  hmac_drbg.c md.c oid.c pem.c pk.c pk_wrap.c pkparse.c platform_util.c rsa.c \
  rsa_internal.c sha1.c sha256.c ssl_ciphersuites.c ssl_cli.c ssl_msg.c ssl_tls.c \
  x509.c x509_crt.c)

endif
endif
