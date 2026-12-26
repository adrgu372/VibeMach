#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
if (( $# < 1 )); then echo 'Usage: bash v07/build.sh NAME [NAME ...]' >&2; exit 2; fi
out=$PWD/out-0.7
if [[ -L "$out" || -e "$out" ]]; then
    if [[ -L "$out" || ! -d "$out" || ! -O "$out" || -n "$(ls -A -- "$out")" ]]; then
        echo "Refusing to overwrite existing output: $out" >&2
        exit 1
    fi
    chmod 700 "$out"
else
    mkdir "$out"
fi
sh v07/bridge.sh
export VM_RAMFS="$out/private.vrf"
python3 v07/accounts.py developer-full/initramfs.vrf "$VM_RAMFS" "$@"
bash browser-port/native/build-browser.sh
VM_BUILD_VERSION=0.7-preview bash build-cssfix-kernel.sh "$out"
cp --sparse=always vibemach-cssfix/browser.ext4 "$out/browser.ext4"
(
    cd "$out"
    debugfs -w -R 'rm /vibeweb' browser.ext4
    debugfs -w -R 'write ../browser-port/native/vibeweb-browser.elf /vibeweb' browser.ext4
    debugfs -w -R 'sif /vibeweb mode 0100755' browser.ext4
    debugfs -R 'dump /vibeweb verify.elf' browser.ext4
    cmp verify.elf ../browser-port/native/vibeweb-browser.elf
    rm verify.elf
    e2fsck -fn browser.ext4
)
bash build-pi-browser.sh '' "$out/VibeMach-0.7-preview-Pi.img"
sh check-pi-bios.sh
(cd "$out"; sha256sum kernel.img browser.ext4 VibeMach-0.7-preview-Pi.img.xz >SHA256SUMS)
echo 'Private images in out-0.7. Run bash v07/run.sh for QEMU.'
