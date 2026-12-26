#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
K=source/qemu/native/services-qemu
${CROSS_COMPILE:-aarch64-linux-gnu-}gcc -mcpu=cortex-a53 -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -isystem unix/out/sdk/sysroot/usr/include -I"$K" -I"$K/abi" -c source/qemu/ports/musl/bridge.c -o unix/out/sdk/bridge.o
