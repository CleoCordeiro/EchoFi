/* Arquivos no LittleFS e o que a rota /api/lfs/ deixa passar (testado no PC em host/test_storage.c). */
#ifndef ECHOFI_STORAGE_H
#define ECHOFI_STORAGE_H

#define ECHOFI_NAMES_FILE "echofi/nomes.json"
#define ECHOFI_CERT_FILE "echofi/client.pem"
#define ECHOFI_KEY_FILE "echofi/client.key"
#define ECHOFI_UPLOAD_MAX 4096 /* maior arquivo aceito pela rota */

/* Substitui o arquivo sem remover antes: o LittleFS só troca o conteúdo ao fechar, então falta de
 * espaço ou queda de energia deixam o antigo. Nunca apagar para abrir espaço. 0 = gravou. */
int echofi_storage_write(const char *name, const void *data, int len);

/* Lê um registro de tamanho fixo. -1 se não existe ou tem outro tamanho (dst não é mexido). */
int echofi_storage_read_exact(const char *name, void *dst, int len);

/* Lista fechada da rota /api/lfs/<path>: só os nomes podem ser lidos (nunca a chave, a senha do
 * Bluetooth nem a identidade do Firebase); gravar, só os nomes e o certificado do ar. */
int echofi_storage_web_allowed(const char *path, int write);

#endif
