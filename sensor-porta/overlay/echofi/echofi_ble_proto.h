/* Protocolo de configuração por Bluetooth LE (documentado em docs/ble-gatt.md).
 * Portátil e sem E/S: não conhece o BLE do SDK. O lado BLE entrega os bytes que
 * chegam com efb_rx() e uma tarefa chama efb_poll(); as respostas saem pelo
 * host->send(), um pedaço (até EFB_CHUNK bytes) por vez.
 *
 * Quadro (mensagem) = [op][carga...], de até EFB_FRAME_MAX bytes. Como um quadro é
 * maior que um pacote BLE, ele viaja em pedaços de, no máximo, EFB_CHUNK bytes:
 *   byte 0 do pedaço: bit 7 = primeiro, bit 6 = último, bits 0-5 = nº do pedaço (mod 64)
 *   bytes seguintes: dados do quadro
 * Um pedaço "primeiro" sempre recomeça a montagem (sem perder o sincronismo). */
#ifndef ECHOFI_BLE_PROTO_H
#define ECHOFI_BLE_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define EFB_PROTO_VERSION 1
#define EFB_CHUNK 20        /* tamanho máximo de um pedaço (MTU padrão 23 - 3) */
#define EFB_FRAME_MAX 640   /* op + carga */
#define EFB_FILE_MAX 3072   /* certificado ou chave */
#define EFB_FILE_DATA_MAX 400
#define EFB_DEFAULT_PASS "echofi" /* senha de fábrica; o app manda trocar (SETPASS) */
#define EFB_PASS_MIN 4
#define EFB_PASS_MAX 31
#define EFB_AUTH_TRIES 5          /* AUTH errado 5 vezes encerra a sessão */

/* pedido: op; resposta: op | 0x80; op desconhecido: 0xFF */
enum {
    EFB_OP_HELLO = 0x01,      /* carga: versão do cliente (1 byte) */
    EFB_OP_GET = 0x02,        /* sem carga */
    EFB_OP_WIFI = 0x03,       /* carga: ssid '\0' senha */
    EFB_OP_CFG = 0x04,        /* carga: JSON de echofi_settings (di, ip, port, wait_s, retry_s, max_tries) */
    EFB_OP_FILE_BEGIN = 0x05, /* carga: slot(1) total(u16) crc32(u32) */
    EFB_OP_FILE_DATA = 0x06,  /* carga: offset(u16) bytes... */
    EFB_OP_FILE_END = 0x07,   /* sem carga */
    EFB_OP_SCAN = 0x08,       /* sem carga: procura ares na rede (demora ~10 s) */
    EFB_OP_TEST = 0x09,       /* sem carga: leitura do ar (só lê); resultado em GET */
    EFB_OP_SAVE = 0x0A,       /* aplica o Wi-Fi guardado e reinicia */
    EFB_OP_EXIT = 0x0B,       /* encerra a sessão sem aplicar o Wi-Fi */
    EFB_OP_AUTH = 0x0C,       /* carga: HMAC-SHA256(senha, nonce do HELLO), 32 bytes */
    EFB_OP_SETPASS = 0x0D,    /* carga: len(1) + nova senha (len bytes) XOR keystream; só depois do AUTH */
    EFB_OP_PINS = 0x0E, /* níveis dos pinos, para descobrir o do ímã e o do botão */
    EFB_OP_UNKNOWN = 0xFF
};
enum { EFB_SLOT_PEM = 1, EFB_SLOT_KEY = 2 };

typedef struct {
    void *ctx;
    const char *(*id)(void *ctx);                        /* sufixo do nome, ex.: "AB12" */
    unsigned (*seconds_left)(void *ctx);                 /* tempo até o Bluetooth desligar */
    int (*get_state)(void *ctx, char *out, size_t max);  /* objeto JSON completo; -1 se não couber */
    int (*set_wifi)(void *ctx, const char *ssid, const char *pass); /* só guarda; vale no SAVE */
    int (*set_cfg)(void *ctx, const char *json);         /* valida e grava; 0 = ok */
    int (*put_file)(void *ctx, int slot, const uint8_t *data, size_t len); /* grava no LittleFS; 0 = ok */
    int (*scan)(void *ctx, char *out, size_t max);       /* objeto JSON com os ares achados */
    int (*test)(void *ctx);                              /* inicia a leitura do ar; 0 = ok, 1 = ocupado */
    int (*save)(void *ctx);                              /* aplica e reinicia (depois da resposta) */
    void (*exit_)(void *ctx);                            /* encerra a sessão */
    int (*send)(void *ctx, const uint8_t *chunk, size_t len); /* 0 = enviado; bloqueia até caber */
    int (*get_pass)(void *ctx, char *out, size_t max);   /* senha guardada (texto); 0 = nenhuma (vale a de fábrica) */
    int (*set_pass)(void *ctx, const char *pass);        /* guarda a nova senha; 0 = ok */
    void (*random)(void *ctx, uint8_t *out, size_t n);   /* bytes aleatórios (nonces) */
    int (*pins)(void *ctx, int pull, char *out, size_t max); /* níveis dos pinos em JSON; pull: 1 = para cima, 2 = para baixo */
} efb_host_t;

typedef struct {
    const efb_host_t *h;
    /* montagem do quadro de entrada */
    uint8_t rx[EFB_FRAME_MAX];
    uint16_t rx_n;
    uint8_t rx_seq;
    volatile uint8_t ready;  /* 1 = há um quadro completo esperando efb_poll() */
    uint8_t rx_err;          /* 1 = pedaço perdido ou quadro grande demais */
    uint8_t overrun;         /* chegou quadro com outro ainda esperando */
    uint16_t ready_n;
    /* envio de arquivo em andamento */
    uint8_t *file;
    uint16_t file_total, file_got;
    uint8_t file_slot;
    uint32_t file_crc;
    uint8_t tx_seq;
    /* autenticação */
    char pass[EFB_PASS_MAX + 1];
    uint8_t pass_default;   /* 1 = ainda é a senha de fábrica */
    uint8_t pass_loaded;
    uint8_t nonce[8];       /* do último HELLO; vale para um AUTH */
    uint8_t nonce_ok;
    uint8_t n2[8];          /* vale para um SETPASS */
    uint8_t authed;
    uint8_t fails;
    char tx[EFB_FRAME_MAX + 8];
} efb_t;

void efb_init(efb_t *p, const efb_host_t *h);
void efb_free(efb_t *p); /* solta o buffer de arquivo, se houver */

/* Recebe um pedaço (um pacote do BLE). Pode rodar na tarefa do BLE: só copia. */
void efb_rx(efb_t *p, const uint8_t *data, size_t len);

/* Processa o quadro completo, se houver, e responde. Devolve 1 se processou algo. */
int efb_poll(efb_t *p);

/* Escreve a resposta (op|0x80 + JSON) em pedaços por host->send. */
int efb_send_frame(efb_t *p, uint8_t op, const char *payload, size_t n);

/* SHA-256 e HMAC-SHA256 (portáteis, sem mbedTLS) */
void efb_sha256(const uint8_t *d, size_t n, uint8_t out[32]);
void efb_hmac_sha256(const uint8_t *key, size_t klen, const uint8_t *msg, size_t mlen, uint8_t out[32]);

uint32_t efb_crc32(const uint8_t *d, size_t n); /* mesmo CRC32 do zlib */
size_t efb_json_escape(char *dst, size_t max, const char *src); /* "..." sem as aspas; devolve o tamanho */

#endif
