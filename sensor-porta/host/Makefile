# Compila no Linux/macOS/MSYS2. Precisa de mbedTLS 2.28.x (a mesma série do
# firmware): MBEDTLS=/caminho/da/instalacao (com include/ e lib/).
MBEDTLS ?= /usr
# LittleFS do firmware (baixado pelo ../build.sh); sem ele, test_storage fica de fora
LFS_SRC ?= ../work/OpenBK7231T_App/src/littlefs
STORAGE := $(if $(wildcard $(LFS_SRC)/lfs.c),test_storage)
CORE := ../overlay/echofi
CFLAGS += -std=c99 -Wall -Wextra -Werror -I$(CORE) -I$(MBEDTLS)/include
LDLIBS += -L$(MBEDTLS)/lib -lmbedtls -lmbedx509 -lmbedcrypto

all: read_air test_coap test_logic test_settings test_door test_hold test_led test_sync test_update test_post test_cloud test_text fake_air test_ble_proto ble_sim $(STORAGE)
read_air: read_air.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_coap: test_coap.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^
test_cloud: test_cloud.c $(CORE)/echofi_cloud.c $(CORE)/echofi_json.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_logic: test_logic.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_hold: test_hold.c $(CORE)/echofi_hold.c
	$(CC) $(CFLAGS) -o $@ $^
test_led: test_led.c $(CORE)/echofi_led.c
	$(CC) $(CFLAGS) -o $@ $^
test_sync: test_sync.c $(CORE)/echofi_sync.c
	$(CC) $(CFLAGS) -o $@ $^
test_update: test_update.c $(CORE)/echofi_update.c $(CORE)/echofi_json.c
	$(CC) $(CFLAGS) -o $@ $^
test_door: test_door.c $(CORE)/echofi_door.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_settings: test_settings.c $(CORE)/echofi_settings.c $(CORE)/echofi_json.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_post: test_post.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_text: test_text.c $(CORE)/echofi_text.c
	$(CC) $(CFLAGS) -o $@ $^
test_storage: test_storage.c $(CORE)/echofi_storage.c $(LFS_SRC)/lfs.c $(LFS_SRC)/lfs_util.c
	$(CC) $(CFLAGS) -DECHOFI_HOST -include stdlib.h -Dos_malloc=malloc -Dos_free=free -DLFS_NO_DEBUG -DLFS_NO_WARN -DLFS_NO_ERROR -I$(LFS_SRC) -o $@ $^
test_ble_proto: test_ble_proto.c $(CORE)/echofi_ble_proto.c $(CORE)/echofi_text.c
	$(CC) $(CFLAGS) -o $@ $^
ble_sim: ble_sim.c $(CORE)/echofi_ble_proto.c $(CORE)/echofi_text.c $(CORE)/echofi_settings.c $(CORE)/echofi_json.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
check: test_coap test_logic test_settings test_door test_hold test_led test_sync test_update test_ble_proto test_cloud test_text $(STORAGE)
	./test_text
	$(if $(STORAGE),./test_storage,@echo "test_storage: sem o LittleFS (rode ../build.sh ou passe LFS_SRC=)")
	./test_coap
	./test_cloud
	./test_logic
	./test_settings
	./test_door
	./test_hold
	./test_led
	./test_sync
	./test_update
	./test_ble_proto
clean:
	rm -f fake_air fake_air.exe
	rm -f test_update test_sync test_text test_storage test_cloud test_door test_hold test_led test_ble_proto ble_sim test_logic test_settings test_post read_air test_coap read_air.exe test_coap.exe

fake_air: fake_air.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
