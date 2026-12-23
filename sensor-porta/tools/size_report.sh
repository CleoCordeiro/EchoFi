#!/usr/bin/env bash
# Uso: size_report.sh <.axf> <.map> <.bin QIO>
# Flash = tamanho da imagem. RAM estática = data+bss do .axf; o heap livre
# NÃO sai do build: é o que o comando EchoFiHeap mostra no aparelho.
set -euo pipefail
AXF="$1"; MAP="$2"; BIN="$3"
SIZE="${OBK_WORK:-$(dirname "$0")/../work}/OpenBK7231T_App/sdk/OpenBK7231N/platforms/bk7231n/toolchain/gcc-arm-none-eabi-4_9-2015q1/bin/arm-none-eabi-size"
echo "imagem de flash (QIO): $(stat -c %s "$BIN") bytes"
echo "app .bin (sem bootloader): $(stat -c %s "${AXF%.axf}.bin") bytes"
"$SIZE" "$AXF" | tail -1 | awk '{printf "text=%d data=%d bss=%d  -> RAM estática (data+bss) = %d bytes\n",$1,$2,$3,$2+$3}'
echo "(o BK7231N tem 256 KB de RAM; heap livre real: comando EchoFiHeap no aparelho)"
