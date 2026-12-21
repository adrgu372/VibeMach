#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
make TARGET=qemu CROSS_COMPILE= CC_ARM='clang --target=aarch64-none-elf' LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy AR_ARM=llvm-ar all
cp build/services-qemu/app-desktop.elf VibeDesktopKDE/desktop.elf
