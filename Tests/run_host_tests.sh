#!/bin/sh
set -eu

cc -std=c11 -Wall -Wextra -Werror -DEXP1_HOST_TEST \
  -ITests/host_stubs -ICore/Inc \
  Tests/test_exp1.c Core/Src/exp1_eddy_current.c Core/Src/exp1_uart_protocol.c \
  -lm -o build/exp1_host_tests

build/exp1_host_tests
