#!/bin/sh
# Compila e roda os testes da lógica pura no PC (precisa de gcc).
set -e
cd "$(dirname "$0")"
gcc -Wall -Wextra -O1 -I../main -Istubs test_host.c ../main/door_image.c ../main/schedule.c ../main/config_rules.c -lm -o /tmp/echofi_test_host
/tmp/echofi_test_host
