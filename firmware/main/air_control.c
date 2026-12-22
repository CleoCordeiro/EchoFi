/* Controle LOCAL do ar-condicionado Samsung WindFree (2024, firmware
 * ARA-WW-TP1-24): CoAP sobre DTLS 1.2 (ECDHE-ECDSA-AES128-GCM-SHA256),
 * porta 49154, certificado de cliente autoassinado (RSA 2048) já presente
 * na ACL do aparelho com permissão total. Sem nuvem e sem token.
 *
 *   GET  /power/vs/0  -> CBOR {"x.com.samsung.da.power": "On"|"Off", ...}
 *   POST /power/vs/0  <- CBOR {"x.com.samsung.da.power": "Off"}
 *
 * Detalhes medidos no PC do Cléo (13 e 21/12): depois do handshake o
 * primeiro GET já é aceito; GET é CON com token de 4 bytes, Accept 60
 * (CBOR), até 3 envios de 4 s; POST uma vez, espera até 8 s; a resposta é
 * um mapa CBOR de tamanho indefinido (por isso o parser só procura a
 * chave e lê o texto que vem depois).
 *
 * O certificado do ar NÃO é verificado (a cadeia da Samsung usa SHA-1 e a
 * rede é a de casa); a autenticação que vale é a do aparelho aceitando o
 * nosso certificado de cliente. firmware/certs/client.pem e client.key
 * ficam fora do git (.gitignore). Sem eles o ar é "inalcançável". */
#include "air_control.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/etharp.h"
#include "lwip/sockets.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

static const char *TAG = "air";

#define POWER_KEY "x.com.samsung.da.power"
#define CBOR_CT   60
#define MAX_PKT   1100

static const char *const POWER_PATH[] = {"power", "vs", "0"};
static const char *const OICD_PATH[] = {"oic", "d"};

#ifdef ECHOFI_HAS_AIR_CERT
extern const char cert_start[] asm("_binary_client_pem_start");
extern const char key_start[] asm("_binary_client_key_start");

/* Último IP/porta do ar escolhido, guardado entre deep sleeps. */
static RTC_DATA_ATTR struct {
    bool valid;
    char di[37];
    char ip[16];
    uint16_t port;
} s_cache;

typedef struct {
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context pk;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    int64_t timer_int_us, timer_fin_us, timer_start_us;
} air_conn_t;

/* Timer do DTLS (retransmissão do handshake) com esp_timer. */
static void timer_set(void *ctx, uint32_t int_ms, uint32_t fin_ms)
{
    air_conn_t *c = ctx;
    c->timer_int_us = (int64_t) int_ms * 1000;
    c->timer_fin_us = (int64_t) fin_ms * 1000;
    c->timer_start_us = esp_timer_get_time();
}

static int timer_get(void *ctx)
{
    air_conn_t *c = ctx;
    if (c->timer_fin_us == 0) return -1;
    int64_t el = esp_timer_get_time() - c->timer_start_us;
    if (el >= c->timer_fin_us) return 2;
    if (el >= c->timer_int_us) return 1;
    return 0;
}

static void conn_free(air_conn_t *c)
{
    mbedtls_ssl_close_notify(&c->ssl);
    mbedtls_net_free(&c->net);
    mbedtls_ssl_free(&c->ssl);
    mbedtls_ssl_config_free(&c->conf);
    mbedtls_x509_crt_free(&c->cert);
    mbedtls_pk_free(&c->pk);
    mbedtls_ctr_drbg_free(&c->drbg);
    mbedtls_entropy_free(&c->entropy);
    free(c);
}

static air_conn_t *conn_open(const char *ip, uint16_t port_num)
{
    air_conn_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    mbedtls_net_init(&c->net);
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_x509_crt_init(&c->cert);
    mbedtls_pk_init(&c->pk);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->drbg);

    static const int suites[] = {MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, 0};
    char port[8];
    snprintf(port, sizeof port, "%u", port_num);
    int ret;

    if ((ret = mbedtls_ctr_drbg_seed(&c->drbg, mbedtls_entropy_func, &c->entropy, NULL, 0)) != 0 ||
        (ret = mbedtls_x509_crt_parse(&c->cert, (const unsigned char *) cert_start, strlen(cert_start) + 1)) != 0 ||
        (ret = mbedtls_pk_parse_key(&c->pk, (const unsigned char *) key_start, strlen(key_start) + 1,
                                    NULL, 0, mbedtls_ctr_drbg_random, &c->drbg)) != 0 ||
        (ret = mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0 ||
        (ret = mbedtls_ssl_conf_own_cert(&c->conf, &c->cert, &c->pk)) != 0) {
        ESP_LOGE(TAG, "preparo do TLS falhou: -0x%04x", -ret);
        goto fail;
    }
    mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->drbg);
    mbedtls_ssl_conf_ciphersuites(&c->conf, suites);
    mbedtls_ssl_conf_min_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_handshake_timeout(&c->conf, 1000, 8000);
    mbedtls_ssl_conf_read_timeout(&c->conf, 4000);

    if ((ret = mbedtls_ssl_setup(&c->ssl, &c->conf)) != 0) {
        ESP_LOGE(TAG, "ssl_setup: -0x%04x", -ret);
        goto fail;
    }
    mbedtls_ssl_set_mtu(&c->ssl, 1200);
    mbedtls_ssl_set_timer_cb(&c->ssl, c, timer_set, timer_get);

    if ((ret = mbedtls_net_connect(&c->net, ip, port, MBEDTLS_NET_PROTO_UDP)) != 0) {
        ESP_LOGE(TAG, "UDP para %s:%s falhou: -0x%04x", ip, port, -ret);
        goto fail;
    }
    mbedtls_ssl_set_bio(&c->ssl, &c->net, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);

    while ((ret = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            ESP_LOGE(TAG, "handshake DTLS falhou: -0x%04x (a porta do ar pode ter mudado)", -ret);
            goto fail;
        }
    }
    return c;
fail:
    conn_free(c);
    return NULL;
}

/* ---- CoAP mínimo (RFC 7252) ---- */

static size_t put_opt(uint8_t *p, int *last, int num, const uint8_t *val, size_t len)
{
    /* delta e tamanho cabem em um nibble neste uso (< 13). */
    p[0] = (uint8_t) (((num - *last) << 4) | len);
    memcpy(p + 1, val, len);
    *last = num;
    return 1 + len;
}

/* Monta GET (payload==NULL) ou POST do caminho dado. Devolve o tamanho. */
static size_t coap_build(uint8_t *buf, uint16_t mid, const uint8_t token[4],
                         const char *const *path, int nseg,
                         const uint8_t *payload, size_t plen)
{
    size_t n = 0;
    buf[n++] = 0x40 | 4;                       /* ver 1, CON, TKL 4 */
    buf[n++] = payload ? 2 : 1;                /* POST=0.02, GET=0.01 */
    buf[n++] = mid >> 8;
    buf[n++] = mid & 0xff;
    memcpy(buf + n, token, 4);
    n += 4;
    int last = 0;
    for (int i = 0; i < nseg; i++) {
        n += put_opt(buf + n, &last, 11, (const uint8_t *) path[i], strlen(path[i]));
    }
    const uint8_t ct = CBOR_CT;
    if (payload) n += put_opt(buf + n, &last, 12, &ct, 1); /* Content-Format */
    n += put_opt(buf + n, &last, 17, &ct, 1);              /* Accept */
    if (payload) {
        buf[n++] = 0xFF;
        memcpy(buf + n, payload, plen);
        n += plen;
    }
    return n;
}

/* Faz CoAP request e devolve o payload da resposta em out (código em
 * *code, formato 0.dd -> classe*32+dd). Retorna tamanho do payload ou -1. */
static int coap_request_inner(air_conn_t *c, const char *const *path, int nseg,
                              const uint8_t *payload, size_t plen, int tries,
                              uint8_t *out, size_t out_max, int *code,
                              uint8_t *req, uint8_t *rsp);

static int coap_request(air_conn_t *c, const char *const *path, int nseg,
                        const uint8_t *payload, size_t plen,
                        int tries, uint8_t *out, size_t out_max, int *code)
{
    uint8_t *req = malloc(2 * MAX_PKT); /* heap: a pilha da main é pequena */
    if (!req) return -1;
    uint8_t *rsp = req + MAX_PKT;
    int ret = coap_request_inner(c, path, nseg, payload, plen, tries, out, out_max, code, req, rsp);
    free(req);
    return ret;
}

static int coap_request_inner(air_conn_t *c, const char *const *path, int nseg,
                              const uint8_t *payload, size_t plen, int tries,
                              uint8_t *out, size_t out_max, int *code,
                              uint8_t *req, uint8_t *rsp)
{
    uint8_t token[4];
    uint16_t mid = (uint16_t) esp_random();
    esp_fill_random(token, 4);
    size_t rlen = coap_build(req, mid, token, path, nseg, payload, plen);

    for (int t = 0; t < tries; t++) {
        if (mbedtls_ssl_write(&c->ssl, req, rlen) < 0) return -1;

        /* até 2 leituras de 4 s por envio (a resposta pode vir separada) */
        for (int w = 0; w < 2; w++) {
            int n = mbedtls_ssl_read(&c->ssl, rsp, sizeof rsp);
            if (n == MBEDTLS_ERR_SSL_TIMEOUT) break;
            if (n < 4) return -1;

            int type = (rsp[0] >> 4) & 3, tkl = rsp[0] & 0x0f, cls = rsp[1];
            uint16_t rmid = (rsp[2] << 8) | rsp[3];
            if (cls == 0) {              /* vazio: ACK da nossa CON ou ping */
                if (type == 2 && rmid == mid) { w = -1; /* resposta separada vem a seguir */ }
                continue;
            }
            if (tkl != 4 || n < 8 || memcmp(rsp + 4, token, 4) != 0) continue; /* de outro pedido */
            if (type == 0) {             /* resposta CON: precisa de ACK */
                uint8_t ack[4] = {0x60, 0, rsp[2], rsp[3]};
                mbedtls_ssl_write(&c->ssl, ack, sizeof ack);
            }
            /* pula as options até o marcador 0xFF */
            size_t i = 8;
            while (i < (size_t) n && rsp[i] != 0xFF) {
                int d = rsp[i] >> 4, l = rsp[i] & 0x0f;
                i++;
                if (d == 13) i++; else if (d == 14) i += 2;
                if (l == 13) { l = rsp[i] + 13; i++; } else if (l == 14) { l = ((rsp[i] << 8) | rsp[i + 1]) + 269; i += 2; }
                i += l;
            }
            *code = ((rsp[1] >> 5) * 100) + (rsp[1] & 0x1f); /* 2.05 -> 205 */
            if (i < (size_t) n && rsp[i] == 0xFF) {
                size_t pl = n - (i + 1);
                if (pl > out_max) pl = out_max;
                memcpy(out, rsp + i + 1, pl);
                return (int) pl;
            }
            return 0;
        }
    }
    return -1;
}

/* Procura "x.com.samsung.da.power" no CBOR e devolve 1 (On), 0 (Off), -1. */
static int parse_power(const uint8_t *p, size_t n)
{
    const size_t klen = strlen(POWER_KEY);
    for (size_t i = 0; i + klen + 2 < n; i++) {
        if (p[i] == (0x60 | klen) && memcmp(p + i + 1, POWER_KEY, klen) == 0) {
            const uint8_t *v = p + i + 1 + klen;
            if (v[0] == 0x62 && memcmp(v + 1, "On", 2) == 0) return 1;
            if (v[0] == 0x63 && memcmp(v + 1, "Off", 3) == 0) return 0;
        }
    }
    return -1;
}

static air_power_t read_power(air_conn_t *c)
{
    uint8_t body[256];
    int code = 0;
    int n = coap_request(c, POWER_PATH, 3, NULL, 0, 3, body, sizeof body, &code);
    if (n < 0 || code != 205) {
        ESP_LOGW(TAG, "GET /power/vs/0 falhou (n=%d, código %d.%02d)", n, code / 100, code % 100);
        return AIR_ERROR;
    }
    int p = parse_power(body, n);
    return p < 0 ? AIR_ERROR : (p ? AIR_ON : AIR_OFF);
}

/* ---- Descoberta OCF (multicast) e escolha do ar pelo di ---- */

#define OCF_MCAST_ADDR "224.0.1.187"
#define OCF_MCAST_PORT 5683

/* GET /oic/res?rt=oic.r.doxm, NON, Accept CBOR: cada aparelho responde em
 * um datagrama só (~174 bytes) com o di e a porta segura. */
static size_t build_discovery(uint8_t *b, uint16_t mid, const uint8_t token[8])
{
    size_t n = 0;
    b[n++] = 0x58; b[n++] = 0x01; b[n++] = mid >> 8; b[n++] = mid & 0xff;
    memcpy(b + n, token, 8); n += 8;
    b[n++] = 0xb3; memcpy(b + n, "oic", 3); n += 3;
    b[n++] = 0x03; memcpy(b + n, "res", 3); n += 3;
    b[n++] = 0x4d; b[n++] = 0x00; memcpy(b + n, "rt=oic.r.doxm", 13); n += 13;
    b[n++] = 0x21; b[n++] = 0x3c;
    return n;
}

/* Extrai o di (texto de 36 chars) e a porta segura do CBOR da resposta.
 * Procura as chaves no byte stream (o mapa vem com tamanho indefinido). */
static bool parse_discovery(const uint8_t *p, size_t n, char di[37], uint16_t *port)
{
    bool have_di = false, have_port = false;
    for (size_t i = 0; i + 5 < n; i++) {
        if (!have_di && p[i] == 0x62 && p[i + 1] == 'd' && p[i + 2] == 'i' && p[i + 3] == 0x78 &&
            p[i + 4] == 36 && i + 5 + 36 <= n) {
            memcpy(di, p + i + 5, 36);
            di[36] = 0;
            have_di = true;
        }
        if (!have_port && p[i] == 0x64 && memcmp(p + i + 1, "port", 4) == 0 && i + 7 < n) {
            if (p[i + 5] == 0x19) { *port = (p[i + 6] << 8) | p[i + 7]; have_port = true; }
            else if (p[i + 5] == 0x18) { *port = p[i + 6]; have_port = true; }
        }
    }
    return have_di && have_port;
}

/* Lê uma resposta de descoberta (se houver dentro do SO_RCVTIMEO do socket)
 * e acrescenta em out[] se for um aparelho novo. */
static void rx_one(int sock, uint8_t *rsp, air_found_t *out, int *found, int max)
{
    struct sockaddr_in src;
    socklen_t sl = sizeof src;
    int r = recvfrom(sock, rsp, MAX_PKT, 0, (struct sockaddr *) &src, &sl);
    if (r < 12 || *found >= max) return;

    size_t i = 4 + (rsp[0] & 0x0f);
    while (i < (size_t) r && rsp[i] != 0xFF) { /* pula as options */
        int d = rsp[i] >> 4, l = rsp[i] & 0x0f;
        i++;
        if (d == 13) i++; else if (d == 14) i += 2;
        if (l == 13) { l = rsp[i] + 13; i++; } else if (l == 14) { l = ((rsp[i] << 8) | rsp[i + 1]) + 269; i += 2; }
        i += l;
    }
    if (i >= (size_t) r) return;

    air_found_t f = {0};
    if (!parse_discovery(rsp + i + 1, r - (i + 1), f.di, &f.port)) return;
    inet_ntop(AF_INET, &src.sin_addr, f.ip, sizeof f.ip);
    for (int k = 0; k < *found; k++) if (strcmp(out[k].di, f.di) == 0) return;

    struct eth_addr *eth = NULL;
    const ip4_addr_t *ipr = NULL;
    ip4_addr_t ip4 = {.addr = src.sin_addr.s_addr};
    if (etharp_find_addr(NULL, &ip4, &eth, &ipr) >= 0 && eth) {
        memcpy(f.mac, eth->addr, 6);
        f.mac_ok = true;
    }
    out[(*found)++] = f;
}

static bool has_di(const air_found_t *out, int found, const char *di)
{
    for (int i = 0; i < found; i++) if (strcmp(out[i].di, di) == 0) return true;
    return false;
}

static void set_rx_timeout(int sock, int ms)
{
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* Lê respostas por `ms` milissegundos de relógio (não por número de leituras). */
static void drain_for(int sock, uint8_t *rsp, air_found_t *out, int *found, int max, int ms)
{
    int64_t end = esp_timer_get_time() + (int64_t) ms * 1000;
    set_rx_timeout(sock, 20);
    while (esp_timer_get_time() < end && *found < max) rx_one(sock, rsp, out, found, max);
}

static void send_discovery_unicast(int sock, uint32_t ip_net_order)
{
    uint8_t pkt[48], token[8];
    esp_fill_random(token, 8);
    size_t n = build_discovery(pkt, (uint16_t) esp_random(), token);
    struct sockaddr_in u = {.sin_family = AF_INET, .sin_port = htons(OCF_MCAST_PORT),
                            .sin_addr.s_addr = ip_net_order};
    sendto(sock, pkt, n, 0, (struct sockaddr *) &u, sizeof u);
}

/* Descoberta em duas etapas, porque só o multicast acha poucos aparelhos
 * (testado: 1 de 4): (1) multicast; (2) o MESMO GET /oic/res?rt=oic.r.doxm
 * por unicast na 5683 para cada IP da sub-rede (/24 do próprio IP), 10 ms
 * entre envios, lendo as respostas no meio (~6 s). Para cedo se achar
 * want_di. */
static int scan_impl(air_found_t *out, int max, const char *want_di)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    uint8_t *rsp = malloc(MAX_PKT);
    if (sock < 0 || !rsp) {
        if (sock >= 0) close(sock);
        free(rsp);
        return 0;
    }
    /* Sem economia de energia do Wi-Fi durante a busca: com ela o rádio
     * perde respostas curtas. Volta ao normal no fim. */
    wifi_ps_type_t old_ps = WIFI_PS_MIN_MODEM;
    esp_wifi_get_ps(&old_ps);
    esp_wifi_set_ps(WIFI_PS_NONE);

    uint8_t ttl = 1;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);

    int found = 0;
    uint8_t pkt[48], token[8];

    /* (0) último IP conhecido do ar escolhido (NVS): uma sondagem rápida,
     * também na busca da página (a Suíte escolhida costuma sumir da varredura) */
    {
        char last[16] = "";
        nvs_handle_t h;
        if (nvs_open("echofi", NVS_READONLY, &h) == ESP_OK) {
            size_t len = sizeof last;
            if (nvs_get_str(h, "air_ip", last, &len) != ESP_OK) last[0] = 0;
            nvs_close(h);
        }
        struct in_addr ia;
        if (last[0] && inet_pton(AF_INET, last, &ia) == 1) {
            send_discovery_unicast(sock, ia.s_addr);
            drain_for(sock, rsp, out, &found, max, 150);
            send_discovery_unicast(sock, ia.s_addr);
            drain_for(sock, rsp, out, &found, max, 300);
            if (want_di && has_di(out, found, want_di)) goto done;
        }
    }

    /* (1) multicast */
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(OCF_MCAST_PORT)};
    inet_pton(AF_INET, OCF_MCAST_ADDR, &dst.sin_addr);
    esp_fill_random(token, 8);
    size_t n = build_discovery(pkt, (uint16_t) esp_random(), token);
    sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);
    set_rx_timeout(sock, 100);
    for (int i = 0; i < 10 && found < max; i++) rx_one(sock, rsp, out, &found, max);
    if (want_di && has_di(out, found, want_di)) goto done;

    /* (2) varredura unicast da sub-rede, em lotes de 8 IPs. O lwIP não
     * enfileira o pacote enquanto resolve o ARP (o 1º envio só dispara a
     * pergunta ARP e é descartado), e a tabela ARP tem 10 entradas. Por
     * isso cada lote é enviado duas vezes: a 1ª resolve o ARP, a 2ª, ~150 ms
     * depois e antes de a entrada ser reciclada, entrega a pergunta. */
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t info;
    if (netif && esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr) {
        uint32_t ip_h = ntohl(info.ip.addr);
        uint32_t base = ip_h & 0xFFFFFF00u; /* no máximo o /24 do próprio IP */
        for (uint32_t first = 1; first < 255 && found < max; first += 8) {
            for (int round = 0; round < 2; round++) {
                for (uint32_t host = first; host < first + 8 && host < 255; host++) {
                    if ((base | host) == ip_h) continue;
                    send_discovery_unicast(sock, htonl(base | host));
                }
                drain_for(sock, rsp, out, &found, max, round == 0 ? 150 : 250);
            }
            if (want_di && has_di(out, found, want_di)) goto done;
        }
    }
done:
    esp_wifi_set_ps(old_ps);
    close(sock);
    free(rsp);
    return found;
}

/* Cada busca acha só parte dos aparelhos (a resposta some em ARP/Wi-Fi), então
 * guardamos os já vistos e devolvemos a união. Reinicia junto com a placa. */
static air_found_t s_known[8];
static int s_known_n;

int air_scan(air_found_t *out, int max, int timeout_ms)
{
    (void) timeout_ms; /* a busca leva ~15 s; o parâmetro ficou por compatibilidade */
    air_found_t now[8];
    int n = scan_impl(now, 8, NULL);
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (k < s_known_n && strcmp(s_known[k].di, now[i].di) != 0) k++;
        if (k == s_known_n) {
            if (s_known_n >= 8) continue;
            s_known_n++;
            s_known[k] = now[i];
        } else {
            bool had_mac = s_known[k].mac_ok;
            uint8_t old_mac[6];
            memcpy(old_mac, s_known[k].mac, 6);
            s_known[k] = now[i];
            if (!now[i].mac_ok && had_mac) { /* não perde um MAC já lido */
                memcpy(s_known[k].mac, old_mac, 6);
                s_known[k].mac_ok = true;
            }
        }
    }
    /* guarda o IP do ar escolhido para a próxima sondagem direta */
    char sel[37];
    if (air_get_selected(sel)) {
        for (int i = 0; i < n; i++) {
            if (strcmp(now[i].di, sel) == 0) {
                nvs_handle_t h;
                if (nvs_open("echofi", NVS_READWRITE, &h) == ESP_OK) {
                    nvs_set_str(h, "air_ip", now[i].ip);
                    nvs_commit(h);
                    nvs_close(h);
                }
            }
        }
    }
    int m = s_known_n < max ? s_known_n : max;
    memcpy(out, s_known, m * sizeof(air_found_t));
    return m;
}

/* di escolhido: NVS (página de configuração) > Kconfig. */
bool air_get_selected(char di[37])
{
    nvs_handle_t h;
    di[0] = 0;
    if (nvs_open("echofi", NVS_READONLY, &h) == ESP_OK) {
        size_t len = 37;
        if (nvs_get_str(h, "air_di", di, &len) != ESP_OK) di[0] = 0;
        nvs_close(h);
    }
    if (di[0] == 0 && strlen(CONFIG_ECHOFI_AIR_DI) == 36) strcpy(di, CONFIG_ECHOFI_AIR_DI);
    return di[0] != 0;
}

bool air_select(const char *di)
{
    if (!di || strlen(di) != 36) return false;
    nvs_handle_t h;
    if (nvs_open("echofi", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_str(h, "air_di", di) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    memset(&s_cache, 0, sizeof s_cache); /* esquece o IP do ar anterior */
    return ok;
}

/* Acha o IP/porta atuais do ar escolhido. force=true ignora o cache. */
static bool resolve_target(const char *di, char ip[16], uint16_t *port, bool force, bool *fresh)
{
    *fresh = false;
    if (!force && s_cache.valid && strcmp(s_cache.di, di) == 0) {
        strcpy(ip, s_cache.ip);
        *port = s_cache.port;
        return true;
    }
    air_found_t found[8];
    int n = scan_impl(found, 8, di);
    for (int i = 0; i < n; i++) {
        if (strcmp(found[i].di, di) == 0) {
            s_cache.valid = true;
            strcpy(s_cache.di, di);
            strcpy(s_cache.ip, found[i].ip);
            s_cache.port = found[i].port;
            strcpy(ip, found[i].ip);
            *port = found[i].port;
            *fresh = true; /* o di veio da resposta do próprio aparelho, agora */
            ESP_LOGI(TAG, "ar %s achado em %s:%u", di, ip, *port);
            nvs_handle_t h;
            if (nvs_open("echofi", NVS_READWRITE, &h) == ESP_OK) {
                nvs_set_str(h, "air_ip", ip);
                nvs_commit(h);
                nvs_close(h);
            }
            return true;
        }
    }
    s_cache.valid = false;
    ESP_LOGW(TAG, "ar %s não apareceu na busca (%d aparelhos responderam)", di, n);
    return false;
}

/* Confere, dentro da conexão segura, que o aparelho é mesmo o escolhido:
 * se o IP do cache passou a ser de outro ar, NÃO mandamos comando. */
static bool verify_identity(air_conn_t *c, const char *di)
{
    uint8_t body[400];
    int code = 0;
    int n = coap_request(c, OICD_PATH, 2, NULL, 0, 3, body, sizeof body, &code);
    if (n <= 0 || code != 205) {
        ESP_LOGW(TAG, "GET /oic/d sem resposta útil (n=%d, código %d.%02d)", n, code / 100, code % 100);
        return false;
    }
    char got[37];
    for (int i = 0; i + 5 + 36 <= n; i++) {
        if (body[i] == 0x62 && body[i + 1] == 'd' && body[i + 2] == 'i' && body[i + 3] == 0x78 && body[i + 4] == 36) {
            memcpy(got, body + i + 5, 36);
            got[36] = 0;
            bool same = strcasecmp(got, di) == 0;
            if (!same) ESP_LOGW(TAG, "/oic/d diz di=%s, esperado %s", got, di);
            return same;
        }
    }
    ESP_LOGW(TAG, "/oic/d (%d bytes) sem campo di reconhecível; início: %02x %02x %02x %02x %02x %02x %02x %02x",
             n, body[0], body[1], body[2], body[3], body[4], body[5], body[6], body[7]);
    return false;
}

/* Conexão já confirmada como sendo o ar escolhido. */
static air_conn_t *open_selected(void)
{
    char di[37];
    char ip[16] = "";
    uint16_t port = 0;
    bool have_di = air_get_selected(di);

    if (!have_di) {
        if (strlen(CONFIG_ECHOFI_AIR_IP) == 0) {
            ESP_LOGW(TAG, "nenhum ar escolhido (use a busca na página de configuração)");
            return NULL;
        }
        /* modo legado: IP fixo do menuconfig, sem conferir o di */
        return conn_open(CONFIG_ECHOFI_AIR_IP, CONFIG_ECHOFI_AIR_PORT);
    }

    for (int attempt = 0; attempt < 2; attempt++) {
        bool fresh;
        if (!resolve_target(di, ip, &port, attempt > 0, &fresh)) continue;
        air_conn_t *c = conn_open(ip, port);
        /* IP recém-descoberto: o aparelho acabou de dizer o próprio di, não
         * precisa repetir. IP do cache/NVS pode ter mudado de dono (DHCP):
         * aí confere dentro da conexão antes de qualquer comando. */
        if (c && (fresh || verify_identity(c, di))) return c;
        if (c) {
            ESP_LOGW(TAG, "%s:%u não é o ar escolhido; vou procurar de novo", ip, port);
            conn_free(c);
        }
        s_cache.valid = false;
    }
    return NULL;
}

air_power_t air_get_power(void)
{
    air_conn_t *c = open_selected();
    if (!c) return AIR_ERROR;
    air_power_t p = read_power(c);
    ESP_LOGI(TAG, "ar: %s", p == AIR_ON ? "ligado" : p == AIR_OFF ? "desligado" : "?");
    conn_free(c);
    return p;
}

bool air_turn_off(void)
{
    air_conn_t *c = open_selected();
    if (!c) return false;

    /* {"x.com.samsung.da.power": "Off"} em CBOR */
    uint8_t cbor[2 + 22 + 4];
    size_t n = 0;
    cbor[n++] = 0xA1;
    cbor[n++] = 0x60 | strlen(POWER_KEY);
    memcpy(cbor + n, POWER_KEY, strlen(POWER_KEY));
    n += strlen(POWER_KEY);
    cbor[n++] = 0x63;
    memcpy(cbor + n, "Off", 3);
    n += 3;

    uint8_t body[256];
    int code = 0;
    int r = coap_request(c, POWER_PATH, 3, cbor, n, 1, body, sizeof body, &code);
    bool ok = false;
    if (r >= 0 && code >= 200 && code < 300) {
        for (int i = 0; i < 3 && !ok; i++) { /* confirma lendo de volta */
            vTaskDelay(pdMS_TO_TICKS(1000));
            ok = (read_power(c) == AIR_OFF);
        }
    } else {
        ESP_LOGW(TAG, "POST /power/vs/0 falhou (r=%d, código %d.%02d)", r, code / 100, code % 100);
    }
    ESP_LOGI(TAG, "desligar o ar: %s", ok ? "confirmado" : "NÃO confirmado");
    conn_free(c);
    return ok;
}

#else /* sem certificado */

int air_scan(air_found_t *out, int max, int timeout_ms)
{
    (void) out; (void) max; (void) timeout_ms;
    return 0;
}

bool air_get_selected(char di[37]) { di[0] = 0; return false; }
bool air_select(const char *di) { (void) di; return false; }

air_power_t air_get_power(void)
{
    ESP_LOGW(TAG, "sem firmware/certs/client.pem e client.key: ar tratado como inalcançável");
    return AIR_ERROR;
}

bool air_turn_off(void)
{
    ESP_LOGW(TAG, "sem certificado do cliente: não desligo o ar");
    return false;
}

#endif
