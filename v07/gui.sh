#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Upgrade a completed console build without modifying its private disk.
set -euo pipefail
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
cd "$here/.."
if [[ -d VibeMach-0.7-preview/VibeMach-0.6.1 ]]; then
    cd VibeMach-0.7-preview/VibeMach-0.6.1
fi
if (( !$# )); then echo 'Usage: bash v07/gui.sh NAME [NAME ...]' >&2; exit 2; fi
if [[ ! -f out-0.7/SHA256SUMS || ! -f browser-port/native/vibeweb-browser.elf ]]; then
    echo 'A completed 0.7 build is required. For a fresh checkout use bash v07/prepare.sh NAME.' >&2
    exit 1
fi
if [[ -e out-0.7-plasma || -L out-0.7-plasma ]]; then
    echo 'out-0.7-plasma already exists. Move it aside before rebuilding.' >&2
    exit 1
fi
(cd out-0.7 && sha256sum -c SHA256SUMS)
bash "$here/platform.sh"
bash "$here/audio.sh" --patch-only
stage=$(mktemp -d "$PWD/.gui-XXXXXX")
trap 'rm -rf -- "$stage"' EXIT
cp "$here"/{accounts.py,greeter_font.py,login.c,login-ui.h} "$stage/"
export VM_RAMFS="$stage/private.vrf"
python3 "$stage/accounts.py" developer-full/initramfs.vrf "$VM_RAMFS" "$@"
VM_BUILD_VERSION=0.7-plasma bash build-cssfix-kernel.sh "$stage"
cp --sparse=always out-0.7/browser.ext4 "$stage/browser.ext4"
bash build-pi-browser.sh '' "$stage/VibeMach-0.7-Plasma-Pi.img"
sh check-pi-bios.sh
(
    cd "$stage"
    sha256sum kernel.img browser.ext4 VibeMach-0.7-Plasma-Pi.img.xz >SHA256SUMS
    sha256sum VibeMach-0.7-Plasma-Pi.img.xz >VibeMach-0.7-Plasma-Pi.img.xz.sha256
)
mv -T --no-clobber "$stage" out-0.7-plasma
[[ ! -d "$stage" ]]
echo "Private Pi image: $PWD/out-0.7-plasma/VibeMach-0.7-Plasma-Pi.img.xz"
echo "Start QEMU from the checkout with bash v07/run.sh"
