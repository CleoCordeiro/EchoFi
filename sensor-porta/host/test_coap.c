/* Testes da parte pura (CoAP/CBOR), sem rede nem mbedTLS. */
#include <stdio.h>
#include <string.h>

#include "echofi_coap.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    const uint8_t tok[4] = {1, 2, 3, 4};
    const char *p[] = {"power", "vs", "0"};
    uint8_t b[64];
    size_t n = echofi_coap_build_get(b, sizeof b, 0x1234, tok, p, 3);
    /* 4 hdr + 4 token + (1+5)+(1+2)+(1+1) + Accept(1+1) = 21 */
    CHECK(n == 21);
    CHECK(b[0] == 0x44 && b[1] == 1 && b[2] == 0x12 && b[3] == 0x34);
    CHECK(b[8] == 0xb5 && memcmp(b + 9, "power", 5) == 0); /* Uri-Path 11, delta 11, len 5 */
    CHECK(b[14] == 0x02 && b[15] == 'v');                  /* delta 0, len 2 */
    CHECK(b[n - 2] == 0x61 && b[n - 1] == 60);             /* Accept: delta 6 (11->17), len 1 */
    CHECK(echofi_coap_build_get(b, 10, 1, tok, p, 3) == 0); /* não cabe */

    /* resposta 2.05 ACK com payload CBOR (mapa indefinido) */
    uint8_t r[128] = {0x64, 0x45, 0x12, 0x34, 1, 2, 3, 4, 0xc1, 60, 0xff};
    size_t rn = 11;
    r[rn++] = 0xbf;
    r[rn++] = 0x76; memcpy(r + rn, "x.com.samsung.da.power", 22); rn += 22;
    r[rn++] = 0x62; r[rn++] = 'O'; r[rn++] = 'n';
    r[rn++] = 0xff;
    echofi_rsp_t o;
    CHECK(echofi_coap_parse(r, rn, 0x1234, tok, &o) == ECHOFI_RSP_DATA);
    CHECK(o.code == 205 && !o.needs_ack && o.payload_len == rn - 11);
    CHECK(echofi_parse_power(o.payload, o.payload_len) == 1);
    const uint8_t other[4] = {9, 9, 9, 9};
    CHECK(echofi_coap_parse(r, rn, 0x1234, other, &o) == ECHOFI_RSP_BAD);

    /* Off */
    uint8_t off[] = {0xbf, 0x76, 'x','.','c','o','m','.','s','a','m','s','u','n','g','.','d','a','.','p','o','w','e','r',
                     0x63, 'O', 'f', 'f', 0xff};
    CHECK(echofi_parse_power(off, sizeof off) == 0);
    CHECK(echofi_parse_power((const uint8_t *) "\xbf\xff", 2) == -1);

    /* ACK vazio e ACK para CON */
    const uint8_t ea[4] = {0x60, 0, 0x12, 0x34};
    CHECK(echofi_coap_parse(ea, 4, 0x1234, tok, &o) == ECHOFI_RSP_EMPTY_ACK);
    CHECK(echofi_coap_parse(ea, 4, 0x9999, tok, &o) == ECHOFI_RSP_BAD);
    uint8_t ack[4];
    echofi_coap_build_ack(ack, 0xabcd);
    CHECK(ack[0] == 0x60 && ack[1] == 0 && ack[2] == 0xab && ack[3] == 0xcd);

    /* di de 36 chars (0x78 24 não: 36 > 23 usa cabeçalho 0x78 0x24) */
    uint8_t d[64]; size_t dn = 0;
    d[dn++] = 0xbf; d[dn++] = 0x62; d[dn++] = 'd'; d[dn++] = 'i'; d[dn++] = 0x78; d[dn++] = 36;
    memcpy(d + dn, "e296de9c-34bf-e69a-6e16-e728c87fef44", 36); dn += 36; d[dn++] = 0xff;
    char di[40];
    CHECK(echofi_cbor_find_text(d, dn, "di", di, sizeof di) == 36);
    CHECK(strcmp(di, "e296de9c-34bf-e69a-6e16-e728c87fef44") == 0);

    /* lixo e truncamento não podem estourar */
    for (size_t k = 0; k < rn; k++) (void) echofi_coap_parse(r, k, 0x1234, tok, &o);
    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
