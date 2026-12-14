#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$here"
qemu=${QEMU:-qemu-system-aarch64}
command -v "$qemu" >/dev/null || { echo "Missing $qemu (install qemu-system-arm)." >&2; exit 1; }
command -v python3 >/dev/null || { echo 'Missing python3.' >&2; exit 1; }
test -s kernel.img && test -s disk.ext4
if command -v fuser >/dev/null && fuser -s disk.ext4; then echo 'Disk already in use.' >&2; exit 1; fi
printf '\nAt vm> type: run /disk/bin/desktop\nEsc exits desktop; exit shuts down. disk.ext4 is persistent.\n\n'
exec python3 net-launch.py "$qemu" \
 -accel tcg,thread=multi -M virt,gic-version=2,secure=off,virtualization=off \
 -cpu cortex-a53 -smp 4 -m "${QEMU_MEMORY:-512M}" \
 -display "${QEMU_DISPLAY:-gtk}" -serial mon:stdio \
 -global virtio-mmio.force-legacy=false \
 -device virtio-rng-device -device virtio-gpu-device \
 -device virtio-keyboard-device -device virtio-mouse-device \
 -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 \
 -rtc base=localtime -kernel kernel.img \
 -drive file=disk.ext4,format=raw,if=none,id=disk0,cache=writeback \
 -device virtio-blk-device,drive=disk0
