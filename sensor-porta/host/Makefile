# Compila no Linux/macOS/MSYS2. Precisa de mbedTLS 2.28.x (a mesma série do
# firmware): MBEDTLS=/caminho/da/instalacao (com include/ e lib/).
MBEDTLS ?= /usr
CORE := ../overlay/echofi
CFLAGS += -std=c99 -Wall -Wextra -I$(CORE) -I$(MBEDTLS)/include
LDLIBS += -L$(MBEDTLS)/lib -lmbedtls -lmbedx509 -lmbedcrypto

all: read_air test_coap test_logic test_settings test_door test_hold test_led test_post test_cloud fake_air test_ble_proto ble_sim
read_air: read_air.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_coap: test_coap.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^
test_cloud: test_cloud.c $(CORE)/echofi_cloud.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_logic: test_logic.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_hold: test_hold.c $(CORE)/echofi_hold.c
	$(CC) $(CFLAGS) -o $@ $^
test_led: test_led.c $(CORE)/echofi_led.c
	$(CC) $(CFLAGS) -o $@ $^
test_door: test_door.c $(CORE)/echofi_door.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_settings: test_settings.c $(CORE)/echofi_settings.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_post: test_post.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_ble_proto: test_ble_proto.c $(CORE)/echofi_ble_proto.c
	$(CC) $(CFLAGS) -o $@ $^
ble_sim: ble_sim.c $(CORE)/echofi_ble_proto.c $(CORE)/echofi_settings.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
check: test_coap test_logic test_settings test_door test_hold test_led test_ble_proto test_cloud
	./test_coap
	./test_cloud
	./test_logic
	./test_settings
	./test_door
	./test_hold
	./test_led
	./test_ble_proto
clean:
	rm -f fake_air fake_air.exe
	rm -f test_cloud test_door test_hold test_led test_ble_proto ble_sim test_logic test_settings test_post read_air test_coap read_air.exe test_coap.exe

fake_air: fake_air.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
