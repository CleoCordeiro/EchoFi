/* Atualização por Wi-Fi: só aceita firmware assinado com a nossa chave.
 *
 * Arquivo: pacote .rbl + rodapé de 76 bytes
 *   "EFS1" | nível (u32 LE) | tamanho do .rbl (u32 LE) | assinatura ECDSA P-256 (r||s, 64)
 * A assinatura cobre SHA-256(.rbl || os 12 primeiros bytes do rodapé).
 *
 * O bootloader só aplica o que começa com o cabeçalho RBL (96 bytes) na partição
 * OTA. Aqui o cabeçalho fica na RAM e só é gravado depois de tudo conferido: queda
 * de energia ou de Wi-Fi, ou arquivo recusado, deixam o firmware atual como está. */
#ifndef ECHOFI_FW_H
#define ECHOFI_FW_H

#include <stdint.h>

#define ECHOFI_FW_HEAD    96u      /* cabeçalho RBL */
#define ECHOFI_FW_TRAILER 76u
#define ECHOFI_FW_SECTOR  4096u

typedef struct {
    void (*erase)(uint32_t addr);                              /* um setor */
    void (*write)(uint32_t addr, const uint8_t *d, uint32_t n);
    void (*read)(uint32_t addr, uint8_t *d, uint32_t n);
} echofi_fw_io;

typedef enum {
    ECHOFI_FW_OK = 0,
    ECHOFI_FW_ESIZE,      /* tamanho inválido ou grande demais */
    ECHOFI_FW_EINCOMPLETE,/* não chegou inteiro */
    ECHOFI_FW_EFORMAT,    /* não é um .rbl */
    ECHOFI_FW_EUNSIGNED,  /* sem assinatura */
    ECHOFI_FW_ELEVEL,     /* versão antiga bloqueada */
    ECHOFI_FW_ESIGNATURE, /* assinatura não confere */
    ECHOFI_FW_EFLASH,     /* o que foi lido da flash não é o que foi gravado */
    ECHOFI_FW_EMEMORY
} echofi_fw_err;

typedef struct {
    const echofi_fw_io *io;
    uint32_t start, total, max, got;
    uint8_t head[ECHOFI_FW_HEAD];
    uint8_t *sector;      /* ECHOFI_FW_SECTOR bytes, do chamador */
    int failed;
} echofi_fw;

/* total = tamanho do arquivo (0 = desconhecido); limit = fim da área de OTA.
 * Apaga o primeiro setor: nada antigo ali pode ser aplicado. */
echofi_fw_err echofi_fw_begin(echofi_fw *f, const echofi_fw_io *io, uint32_t start,
                              uint32_t limit, uint32_t total, uint8_t *sector);
void echofi_fw_data(echofi_fw *f, const uint8_t *d, uint32_t n);
/* Confere e, só se aprovado, grava o cabeçalho (o bootloader passa a ver o pacote).
 * key = ponto público (65 bytes, 0x04...) ou NULL (build sem chave: não verifica).
 * trial != 0: devolve o resultado da conferência mas aplica mesmo assim. */
echofi_fw_err echofi_fw_end(echofi_fw *f, const uint8_t *key, uint32_t min_level, int trial);
const char *echofi_fw_reason(echofi_fw_err e);

#endif
