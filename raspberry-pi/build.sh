#!/bin/sh
# Cross-compile experimental Pi driver diagnostics, NOT a bootable VibeMach OS.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$here"
for c in clang ld.lld llvm-objcopy python3; do command -v "$c" >/dev/null || { echo "Missing $c" >&2; exit 1; }; done
out=$(mktemp -d);trap 'rm -rf "$out"' EXIT
k=wifi-usb/kernel
p="$k/hal/pizero2w"
case ${PI_DIAG_MODE:-usb} in
  usb) mode=0 ;;
  gpu) mode=1 ;;
  uart) mode=2 ;;
  *) echo 'PI_DIAG_MODE must be usb, gpu or uart' >&2; exit 1 ;;
esac
flags="-DPI_FAST_MMU=${PI_FAST_MMU:-1} -DV3D_DIAG_SINGLE_CORE -DPI_DIAG_MODE=$mode --target=aarch64-none-elf -mcpu=cortex-a53 -mgeneral-regs-only -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -DTARGET_PI -I. -Iadapters -Isdk/include -Idesktop -Issh -I$k -I$p -Iv3d"
objs=''
for src in start.S hal.c pi-cache.c strings.c screen.c pi-main.c firmware.c dhcp.c usb-poll.c net.c fat32.c platform.c desktop/desktop.c desktop/platform-ui.c sdk/format.c ssh/sshd.c ssh/ssh-platform.c ssh/monocypher.c ssh/monocypher-ed25519.c v3d/v3d.c "$p/sdhost.c" "$k/cyw43.c" "$p/sdio_arasan.c" "$p"/usb/*.c; do
  obj="$out/$(basename "$src").o"
  opt=""; case "$src" in desktop/desktop.c|desktop/platform-ui.c|strings.c) opt=-O2;; esac
  clang $flags $opt -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -c "$src" -o "$obj"
  objs="$objs $obj"
done
ld.lld -nostdlib -T link.ld $objs -o "$out/vibepi.elf"
llvm-objcopy -O binary "$out/vibepi.elf" "$out/vibepi8.img"
mkdir -p boot
cp "$out/vibepi8.img" boot/vibepi8.img
cp "$out/vibepi.elf" boot/vibepi.elf
wc -c boot/vibepi8.img
printf 'Built experimental Pi desktop image. No hardware execution claimed.\n'
