/* Servidor web do modo de configuração (só ao ligar a placa). */
#pragma once

#include "esp_err.h"

/* Liga a câmera, sobe o servidor e fica `seconds` segundos. Páginas:
 *   /            prévia ao vivo + formulário da região da porta (ROI)
 *   /snap.jpg    prévia com a ROI desenhada
 *   /snap.pgm    foto crua em tons de cinza (usada pelo tools/capture_door.py)
 *   /roi?x=&y=&w=&h=  grava a ROI (porcentagem da imagem)
 *   /train/shot?label=open|closed[&count=N]  foto de treino no cartão SD
 *   /train/status  contadores e estado do cartão
 *   /air/scan    JSON com os aparelhos OCF da rede e o ar escolhido
 *   /air/select?di=  escolhe o ar (grava na NVS)
 *   /status      JSON: ROI, brilho e o que a rede decidiu agora */
esp_err_t setup_server_run(int seconds);
