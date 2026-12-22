/* Servidor web do modo de configuração (só ao ligar a placa). */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_http_server.h"

/* Liga a câmera, sobe o servidor e fica `seconds` segundos. Páginas:
 *   /            prévia ao vivo + formulário da região da porta (ROI)
 *   /snap.jpg    prévia com a ROI desenhada
 *   /snap.pgm    foto crua em tons de cinza; com ?label=open|closed baixa como
 *                arquivo <label>_<AAAAMMDD-HH>_<MMSS>.pgm (fotos de treino)
 *   /roi?x=&y=&w=&h=  grava a ROI (porcentagem da imagem)
 *   /air/scan    JSON com os aparelhos OCF da rede e o ar escolhido
 *   /air/select?di=  escolhe o ar (grava na NVS)
 *   /status      JSON: ROI, brilho e o que a rede decidiu agora */
esp_err_t setup_server_run(int seconds);

/* Registra as rotas da câmera (/snap.jpg, /snap.pgm, /roi, /status) em um
 * servidor já criado; a câmera precisa estar ligada (door_camera_init). */
void setup_server_register(httpd_handle_t srv);

/* Marca atividade / mede há quanto tempo ninguém usa o servidor (o modo de
 * configuração por BOOT desliga sozinho depois de um tempo parado). */
void setup_server_touch(void);
int64_t setup_server_idle_us(void);

/* Vídeo ao vivo colorido em http://<ip>:81/stream (MJPEG). Só no modo de
 * configuração, com a câmera ligada. Devolve NULL se não subir. */
httpd_handle_t setup_server_start_stream(void);
void setup_server_stop_stream(httpd_handle_t h);
