#define OTA_RECV_TIMEOUT_S 15

/* EchoFi: replaces http_rest_post_flash (only the upload to the OTA partition). */
int http_rest_post_flash(http_request_t *request, int startaddr, int maxaddr)
{
    int total = 0;
    char *writebuf = request->bodystart;
    int writelen = request->bodylen;
    int towrite = request->contentLength >= 0 ? request->contentLength : writelen;

    if (writelen < 0 || towrite <= 0 || writelen > towrite || startaddr != (int) START_ADR_OF_BK_PARTITION_OTA ||
        maxaddr < startaddr || towrite > (int) ECHOFI_OTA_LIMIT - startaddr)
        return http_rest_error(request, 413, "tamanho invalido");

    if (!fw_start(startaddr, towrite))
        return http_rest_error(request, 409, "outra atualizacao em curso ou sem memoria");

    /* a phone that vanishes without closing the connection must not keep the sensor awake */
    struct timeval tv = {OTA_RECV_TIMEOUT_S, 0};
    setsockopt(request->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    for (;;) {
        add_otadata((unsigned char *) writebuf, writelen);
        total += writelen;
        if (total >= towrite) break;
        writebuf = request->received;
        writelen = recv(request->fd, writebuf,
                        towrite - total < request->receivedLenmax ? towrite - total : request->receivedLenmax, 0);
        if (writelen <= 0) break; /* connection dropped or stalled: the header is not written */
    }
    close_ota();

    if (!fw_applied()) return http_rest_error(request, 403, (char *) echofi_fw_reason(g_fw_result));
    http_setup(request, httpMimeTypeJson);
    hprintf255(request, "{\"size\":%d,\"assinatura\":\"%s\"}", total,
               ECHOFI_FW_HAS_KEY ? echofi_fw_reason(g_fw_result) : "nao verificada");
    poststr(request, NULL);
    CFG_IncrementOTACount();
    return 0;
}
