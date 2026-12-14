#!/bin/sh
# Run a graphical demonstration using only a temporary copy of the test disk.
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$project"
p=prebuilt/v$(cat VERSION)
qemu=${QEMU:-qemu-system-aarch64}
command -v "$qemu" >/dev/null
(cd "$p" && sha256sum -c SHA256SUMS)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp --sparse=always "$p/disk.ext4" "$tmp/disk.ext4"
printf '\nAt the vm> prompt, enter: run /bin/desktop-demo\nPress Esc inside the graphical window to return to the shell.\n\n'
"$qemu" -accel tcg,thread=multi -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 -smp 4 -m 128M -display "${QEMU_DISPLAY:-gtk}" -serial stdio -monitor none -global virtio-mmio.force-legacy=false -drive "file=$tmp/disk.ext4,format=raw,if=none,id=vd0,cache=writeback" -device virtio-blk-device,drive=vd0 -object rng-random,id=vrng,filename=/dev/urandom -device virtio-rng-device,rng=vrng -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 -device virtio-gpu-device -device virtio-keyboard-device -device virtio-mouse-device -kernel "$p/kernel.img"
