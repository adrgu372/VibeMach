#!/bin/bash
set -eu
cd "$(dirname "$0")/../out-0.7"
sha256sum -c SHA256SUMS
# Session disk is persistent. Never overwrite it on restart.
if [ ! -e session.ext4 ]; then cp --sparse=always --no-clobber browser.ext4 session.ext4; fi
exec qemu-system-aarch64 -accel tcg,thread=multi -M virt,gic-version=2 -cpu cortex-a53 \
    -smp 4 -m 512M -serial stdio -monitor none -global virtio-mmio.force-legacy=false \
    -device virtio-rng-device -device virtio-gpu-device -device virtio-keyboard-device \
    -device virtio-mouse-device -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 \
    -kernel kernel.img -drive file=session.ext4,format=raw,if=none,id=disk0,cache=writeback \
    -device virtio-blk-device,drive=disk0 -append 'vibemach.desktop=1 vibemach.display=1080p' "$@"
