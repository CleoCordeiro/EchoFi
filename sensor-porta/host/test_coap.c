/* Testes da parte pura (CoAP/CBOR), sem rede nem mbedTLS. */
#include <stdio.h>
#include <string.h>

#include "echofi_coap.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c);                                                      \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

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
    CHECK(b[14] == 0x02 && b[15] == 'v'); /* delta 0, len 2 */
    CHECK(b[n - 2] == 0x61 && b[n - 1] == 60); /* Accept: delta 6 (11->17), len 1 */
    CHECK(echofi_coap_build_get(b, 10, 1, tok, p, 3) == 0); /* não cabe */

    /* resposta 2.05 ACK com payload CBOR (mapa indefinido) */
    uint8_t r[128] = {0x64, 0x45, 0x12, 0x34, 1, 2, 3, 4, 0xc1, 60, 0xff};
    size_t rn = 11;
    r[rn++] = 0xbf;
    r[rn++] = 0x76;
    memcpy(r + rn, "x.com.samsung.da.power", 22);
    rn += 22;
    r[rn++] = 0x62;
    r[rn++] = 'O';
    r[rn++] = 'n';
    r[rn++] = 0xff;
    echofi_rsp_t o;
    CHECK(echofi_coap_parse(r, rn, 0x1234, tok, &o) == ECHOFI_RSP_DATA);
    CHECK(o.code == 205 && !o.needs_ack && o.payload_len == rn - 11);
    CHECK(echofi_parse_power(o.payload, o.payload_len) == 1);
    const uint8_t other[4] = {9, 9, 9, 9};
    CHECK(echofi_coap_parse(r, rn, 0x1234, other, &o) == ECHOFI_RSP_BAD);

    /* Off */
    uint8_t off[] = {0xbf, 0x76, 'x', '.', 'c', 'o', 'm', '.', 's', 'a',  'm', 's', 'u', 'n', 'g',
                     '.',  'd',  'a', '.', 'p', 'o', 'w', 'e', 'r', 0x63, 'O', 'f', 'f', 0xff};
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
    uint8_t d[64];
    size_t dn = 0;
    d[dn++] = 0xbf;
    d[dn++] = 0x62;
    d[dn++] = 'd';
    d[dn++] = 'i';
    d[dn++] = 0x78;
    d[dn++] = 36;
    memcpy(d + dn, "e296de9c-34bf-e69a-6e16-e728c87fef44", 36);
    dn += 36;
    d[dn++] = 0xff;
    char di[40];
    CHECK(echofi_cbor_find_text(d, dn, "di", di, sizeof di) == 36);
    CHECK(strcmp(di, "e296de9c-34bf-e69a-6e16-e728c87fef44") == 0);

    /* lixo e truncamento não podem estourar */
    for (size_t k = 0; k < rn; k++) (void) echofi_coap_parse(r, k, 0x1234, tok, &o);
    /* POST de potência */
    n = echofi_coap_build_post_power(b, sizeof b, 0x0102, tok, 0);
    CHECK(n > 0 && b[1] == 2);
    CHECK(b[n - 4] == 0x63 && memcmp(b + n - 3, "Off", 3) == 0); /* termina em "Off" */
    CHECK(memchr(b, 0xFF, n) != NULL);
    CHECK(echofi_coap_build_post_power(b, 10, 1, tok, 1) == 0);
    n = echofi_coap_build_post_power(b, sizeof b, 0x0102, tok, 1);
    CHECK(n > 0 && b[n - 3] == 0x62 && b[n - 2] == 'O' && b[n - 1] == 'n');

    /* descoberta OCF: pedido e resposta (token de 8) */
    const uint8_t t8[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    n = echofi_ocf_build_discovery(b, sizeof b, 0x0a0b, t8, ECHOFI_RT_DOXM);
    CHECK(n == 4 + 8 + 4 + 4 + 15 + 2 && b[0] == 0x58 && b[n - 1] == 0x3c);
    CHECK(memcmp(b + 12 + 1, "oic", 3) == 0);
    uint8_t dr[96];
    size_t dl = 0;
    dr[dl++] = 0x68;
    dr[dl++] = 0x45;
    dr[dl++] = 0;
    dr[dl++] = 1;
    memcpy(dr + dl, t8, 8);
    dl += 8;
    dr[dl++] = 0xff;
    dr[dl++] = 0xbf;
    dr[dl++] = 0x62;
    dr[dl++] = 'd';
    dr[dl++] = 'i';
    dr[dl++] = 0x78;
    dr[dl++] = 36;
    memcpy(dr + dl, "225bf7d8-fa3e-d7e1-51a1-00b959ff9d22", 36);
    dl += 36;
    dr[dl++] = 0x64;
    memcpy(dr + dl, "port", 4);
    dl += 4;
    dr[dl++] = 0x19;
    dr[dl++] = 0xc0;
    dr[dl++] = 0x02;
    uint16_t port = 0;
    CHECK(echofi_ocf_parse_discovery(dr, dl, di, &port) == 0);
    CHECK(port == 0xc002 && strcmp(di, "225bf7d8-fa3e-d7e1-51a1-00b959ff9d22") == 0);
    for (size_t k = 0; k < dl; k++) (void) echofi_ocf_parse_discovery(dr, k, di, &port);
    CHECK(echofi_ocf_parse_discovery(r, rn, di, &port) == -1); /* resposta de potência não é descoberta */

    /* tipo do aparelho em /oic/d */
    const char ac[] = "\xbf"
                      "bn"
                      "\x61x"
                      "\x74oic.d.airconditioner"
                      "\xff";
    const char tv[] = "\xbf"
                      "bn"
                      "\x61x"
                      "\x68oic.d.tv"
                      "\xff";
    CHECK(echofi_oic_is_ac((const uint8_t *) ac, sizeof ac - 1) == 1);
    CHECK(echofi_oic_is_ac((const uint8_t *) tv, sizeof tv - 1) == 0);
    CHECK(echofi_oic_is_ac((const uint8_t *) ac, 10) == 0);

    puts(fails ? "COM FALHAS" : "ok");
    return fails != 0;
}
