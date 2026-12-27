/* Search for air conditioners on the network. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "../../littlefs/our_lfs.h"

extern int bk_rand(void);

/* ---- OCF discovery (multicast + unicast sweep of the /24), read only ---- */
#define FOUND_MAX 16 /* Samsung devices on the network, before picking out the air conditioners */
#define LATE_MS 3000 /* after the sweep: some units take 2 to 3 s to answer */
#define FIND_PASSES 3 /* looking for one unit: whole sweeps before giving up */
#define MCAST_EVERY 32 /* looking for one unit: repeat the multicast every 4 batches */
#define KIND_TRIES 3
#define KIND_WAIT_MS 1500 /* per GET /oic/d attempt */

/* 1 = a datagram arrived within 20 ms. */
static int udp_poll(int sock, uint8_t *buf, size_t max, size_t *n, struct sockaddr_in *src)
{
    struct timeval tv = {0, 20000};
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(sock, &rs);
    if (select(sock + 1, &rs, NULL, NULL, &tv) <= 0) return 0;
    socklen_t sl = sizeof *src;
    int r = recvfrom(sock, buf, max, 0, (struct sockaddr *) src, &sl);
    if (r <= 0) return 0;
    *n = (size_t) r;
    return 1;
}

/* Collects the responses that arrive within `ms`. With want_di, keeps only that one and stops when found. */
static int collect(int sock, uint32_t ms, echofi_found_t *out, int found, int max, const char *want_di)
{
    uint8_t rsp[400];
    uint32_t end = ef_millis() + ms;
    while ((int32_t) (end - ef_millis()) > 0 && !(want_di && found)) {
        struct sockaddr_in src;
        size_t r;
        echofi_found_t f;
        if (!udp_poll(sock, rsp, sizeof rsp, &r, &src)) continue;
        if (r < 12 || found >= max || echofi_ocf_parse_discovery(rsp, r, f.di, &f.port) != 0 || !f.port) continue;
        if (want_di && strcmp(f.di, want_di)) continue;
        int dup = 0;
        for (int k = 0; k < found; k++)
            if (!strcmp(out[k].di, f.di)) dup = 1;
        if (dup) continue;
        inet_ntop(AF_INET, &src.sin_addr, f.ip, sizeof f.ip);
        out[found++] = f;
    }
    return found;
}

int ef_discover(echofi_found_t *out, int max, const char *want_di)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) return 0;
    uint8_t pkt[64], token[8];
    int found = 0;
    for (int i = 0; i < 8; i++) token[i] = (uint8_t) (bk_rand() >> 4);
    size_t n = echofi_ocf_build_discovery(pkt, sizeof pkt, (uint16_t) bk_rand(), token, ECHOFI_RT_DOXM);

    uint8_t ttl = 1;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(ECHOFI_COAP_PORT)};
    dst.sin_addr.s_addr = inet_addr("224.0.1.187");
    struct sockaddr_in all = dst;
    uint32_t me = ntohl(inet_addr(HAL_GetMyIPString()));
    uint32_t base = me & 0xFFFFFF00u;
    /* Multicast over Wi-Fi loses a good share of the datagrams, and a unit slow to answer ARP can miss
     * the unicast: when looking for one unit, insist. A search for all of them does a single pass. */
    for (int pass = 0; pass < (want_di ? FIND_PASSES : 1) && !(want_di && found); pass++) {
        sendto(sock, pkt, n, 0, (struct sockaddr *) &all, sizeof all);
        for (uint32_t first = 1; first < 255 && !(want_di && found) && found < max; first += 8) {
            if (want_di && first > 1 && (first - 1) % MCAST_EVERY == 0)
                sendto(sock, pkt, n, 0, (struct sockaddr *) &all, sizeof all);
            for (int round = 0; round < 2 && me; round++) { /* 1st round resolves ARP, 2nd delivers */
                for (uint32_t h = first; h < first + 8 && h < 255; h++) {
                    if ((base | h) == me) continue;
                    dst.sin_addr.s_addr = htonl(base | h);
                    sendto(sock, pkt, n, 0, (struct sockaddr *) &dst, sizeof dst);
                }
                found = collect(sock, round ? 250 : 150, out, found, max, want_di);
            }
        }
        found = collect(sock, LATE_MS, out, found, max, want_di); /* the slow ones from the end of the sweep */
    }
    close(sock);
    return found;
}

/* Keeps in `f` only those that declare themselves air conditioners in GET /oic/d (no security, port
 * 5683, read only). Asks all at once; whoever doesn't answer is left out. */
static int only_ac(echofi_found_t *f, int n)
{
    static const char *const path[] = {"oic", "d"};
    uint8_t *rsp = malloc(768);
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    uint8_t token[ECHOFI_COAP_TOKEN_LEN], req[32],
        kind[FOUND_MAX] = {0}; /* 0 no response, 1 air conditioner, 2 other */
    uint16_t mid = (uint16_t) bk_rand();
    int answered = 0, kept = 0;
    for (int i = 0; i < ECHOFI_COAP_TOKEN_LEN; i++) token[i] = (uint8_t) (bk_rand() >> 4);
    size_t len = echofi_coap_build_get(req, sizeof req, mid, token, path, 2);
    if (len) req[0] = (uint8_t) ((req[0] & 0xCF) | 0x10); /* NON, like the app */
    for (int t = 0; rsp && sock >= 0 && len && t < KIND_TRIES && answered < n; t++) {
        for (int i = 0; i < n; i++) {
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(ECHOFI_COAP_PORT)};
            a.sin_addr.s_addr = inet_addr(f[i].ip);
            if (!kind[i]) sendto(sock, req, len, 0, (struct sockaddr *) &a, sizeof a);
        }
        uint32_t end = ef_millis() + KIND_WAIT_MS;
        while ((int32_t) (end - ef_millis()) > 0 && answered < n) {
            struct sockaddr_in src;
            size_t r;
            echofi_rsp_t o;
            if (!udp_poll(sock, rsp, 768, &r, &src)) continue;
            if (echofi_coap_parse(rsp, r, mid, token, &o) != ECHOFI_RSP_DATA || o.code != 205) continue;
            for (int i = 0; i < n; i++) { /* the response may come from another port of the same device */
                if (kind[i] || inet_addr(f[i].ip) != src.sin_addr.s_addr) continue;
                kind[i] = echofi_oic_is_ac(o.payload, o.payload_len) ? 1 : 2;
                answered++;
            }
        }
    }
    for (int i = 0; i < n; i++)
        if (kind[i] == 1) f[kept++] = f[i];
    if (sock >= 0) close(sock);
    free(rsp);
    return kept;
}

/* Search for the page and Bluetooth: air conditioners only, with the name stored in the sensor. */
int ef_scan_json(const char *head, char *out, size_t max)
{
    echofi_found_t *f = malloc(FOUND_MAX * sizeof *f);
    if (!f) return -1;
    int n = only_ac(f, ef_discover(f, FOUND_MAX, NULL));
    byte *names = LFS_ReadFile(ECHOFI_NAMES_FILE);
    int len = echofi_found_to_json(f, n, (const char *) names, head, out, max);
    free(names);
    free(f);
    return len;
}

#endif
