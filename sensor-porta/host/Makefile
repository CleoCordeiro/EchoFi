# Compila no Linux/macOS/MSYS2. Precisa de mbedTLS 2.28.x (a mesma série do
# firmware): MBEDTLS=/caminho/da/instalacao (com include/ e lib/).
MBEDTLS ?= /usr
CORE := ../overlay/echofi
CFLAGS += -std=c99 -Wall -Wextra -I$(CORE) -I$(MBEDTLS)/include
LDLIBS += -L$(MBEDTLS)/lib -lmbedtls -lmbedx509 -lmbedcrypto

all: read_air test_coap test_logic test_settings test_post fake_air
read_air: read_air.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
test_coap: test_coap.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^
test_logic: test_logic.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_settings: test_settings.c $(CORE)/echofi_settings.c $(CORE)/echofi_logic.c
	$(CC) $(CFLAGS) -o $@ $^
test_post: test_post.c $(CORE)/echofi_air.c $(CORE)/echofi_coap.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
check: test_coap test_logic test_settings
	./test_coap
	./test_logic
	./test_settings
clean:
	rm -f fake_air fake_air.exe
	rm -f test_logic test_settings test_post read_air test_coap read_air.exe test_coap.exe

fake_air: fake_air.c
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS) $(WINLIBS)
