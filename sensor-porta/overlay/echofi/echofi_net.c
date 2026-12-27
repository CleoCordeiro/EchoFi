/* Entropy, clock in ms and mbedTLS I/O over lwip sockets. */
#include "echofi_app.h"

#if ENABLE_DRIVER_ECHOFI

#include "lwip/sockets.h"
#include "lwip/inet.h"

/* ---- entropy: the chip's random generator (bk_rand), not srand(time) ---- */
extern int bk_rand(void);
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void) data;
    for (size_t i = 0; i < len; i++) output[i] = (unsigned char) (bk_rand() >> 3);
    *olen = len;
    return 0;
}

uint32_t ef_millis(void) { return (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS); }

/* ---- mbedTLS I/O over a connected lwip UDP socket ---- */
int ef_net_send(void *ctx, const unsigned char *buf, size_t len)
{
    int r = send(*(int *) ctx, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

int ef_net_recv_timeout(void *ctx, unsigned char *buf, size_t len, uint32_t ms)
{
    int fd = *(int *) ctx;
    struct timeval tv = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    fd_set rs;
    FD_ZERO(&rs);
    FD_SET(fd, &rs);
    int s = select(fd + 1, &rs, NULL, NULL, ms ? &tv : NULL);
    if (s == 0) return MBEDTLS_ERR_SSL_TIMEOUT;
    if (s < 0) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    int r = recv(fd, buf, len, 0);
    return r < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : r;
}

int ef_net_recv(void *ctx, unsigned char *buf, size_t len) { return ef_net_recv_timeout(ctx, buf, len, 0); }

#define TASK_STACK 8192 /* TLS needs a large stack */

int ef_task_start(const char *name, beken_thread_function_t fn)
{
    beken_thread_t th;
    return rtos_create_thread(&th, BEKEN_APPLICATION_PRIORITY, name, fn, TASK_STACK, 0) == kNoErr ? 0 : -1;
}

#endif
