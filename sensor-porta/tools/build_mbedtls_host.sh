#!/usr/bin/env bash
# Compila o mbedTLS 2.28.5 (a mesma versão do firmware) para o teste de PC.
# Linux, macOS e Windows (MSYS2 MinGW64: pacman -S mingw-w64-x86_64-{gcc,cmake,make} wget tar).
# Instala em sensor-porta/host/mbedtls-2.28.5-prefix; depois: make -C host MBEDTLS=$PWD/host/mbedtls-2.28.5-prefix
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX="$HERE/host/mbedtls-2.28.5-prefix"
TMP="$(mktemp -d)"
cd "$TMP"
wget -q https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v2.28.5.tar.gz
tar -xf v2.28.5.tar.gz
cmake -S mbedtls-2.28.5 -B b -G "${CMAKE_GENERATOR:-Unix Makefiles}" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release
cmake --build b -j4
cmake --install b
echo "pronto: $PREFIX"
