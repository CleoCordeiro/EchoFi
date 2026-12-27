/* echofi_cloud_download against a local TLS server (test_download.py), with the firmware's mbedTLS
 * configuration. usage: test_download <port> <path> <output> */
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "echofi_cloud.h"

static int fd = -1, port;
static FILE *out;
static uint32_t total, got;

int mbedtls_hardware_poll(void *d, unsigned char *o, size_t len, size_t *olen)
{
    (void) d;
    for (size_t i = 0; i < len; i++) o[i] = (unsigned char) rand();
    *olen = len;
    return 0;
}
static void cl(void *c)
{
    (void) c;
    close(fd);
    fd = -1;
}
static int op(void *c, const char *host)
{
    (void) c;
    (void) host;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t) port)};
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    return connect(fd, (struct sockaddr *) &a, sizeof a);
}
static int snd(void *c, const unsigned char *b, size_t n)
{
    (void) c;
    int r = (int) send(fd, b, n, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}
static int rcv(void *c, unsigned char *b, size_t n, uint32_t ms)
{
    (void) c;
    struct timeval tv = {ms / 1000, (ms % 1000) * 1000};
    fd_set s;
    FD_ZERO(&s);
    FD_SET(fd, &s);
    if (select(fd + 1, &s, NULL, NULL, &tv) <= 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    int r = (int) recv(fd, b, n, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}
static uint32_t ms(void)
{
    struct timeval t;
    gettimeofday(&t, NULL);
    return (uint32_t) (t.tv_sec * 1000 + t.tv_usec / 1000);
}
static int begin(void *c, uint32_t n)
{
    (void) c;
    total = n;
    return n > 600000;
}
static int data(void *c, const uint8_t *d, uint32_t n)
{
    (void) c;
    got += n;
    return fwrite(d, 1, n, out) != n;
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    port = atoi(argv[1]);
    out = fopen(argv[3], "wb");
    const echofi_net_t net = {NULL, op, cl, snd, rcv, ms, NULL};
    const echofi_sink_t sink = {NULL, begin, data};
    char err[64];
    int r = echofi_cloud_download(&net, "localhost", argv[2], &sink, err, sizeof err);
    fclose(out);
    printf("%d %u %u %s\n", r, total, got, err);
    return 0;
}
