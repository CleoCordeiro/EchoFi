#!/usr/bin/env bash
# Uso: size_report.sh <arm-none-eabi-size> <.axf|.elf> <app .bin> <imagem QIO .bin>
# Flash = tamanho do app. RAM estática = data+bss do ELF; o heap livre NÃO sai do
# build: é o que o comando EchoFiHeap mostra no aparelho.
set -euo pipefail
SIZE="$1"; ELF="$2"; APPBIN="$3"; QIO="$4"
echo "imagem de flash completa (QIO): $(stat -c %s "$QIO") bytes"
echo "app .bin: $(stat -c %s "$APPBIN") bytes"
"$SIZE" "$ELF" | tail -1 | awk '{printf "text=%d data=%d bss=%d  -> RAM estática (data+bss) = %d bytes\n",$1,$2,$3,$2+$3}'
echo "(heap livre real: comando EchoFiHeap no aparelho)"
