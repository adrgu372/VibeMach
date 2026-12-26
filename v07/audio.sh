#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd -P)
cd "$here/.."
if [[ -d VibeMach-0.7-preview/VibeMach-0.6.1 ]]; then cd VibeMach-0.7-preview/VibeMach-0.6.1; fi
if [[ ! -f source/qemu/VibeDesktopKDE/time_ui.h ]]; then echo "Prepare the Plasma preview first."; exit 1; fi
if patch -p1 --dry-run --silent --forward --batch --fuzz=0 <"$here/audio.patch" >/dev/null; then
    patch -p1 --forward --batch --fuzz=0 <"$here/audio.patch"
elif ! patch -p1 --dry-run --silent --force --reverse --fuzz=0 <"$here/audio.patch"; then
    echo "Unexpected source changes. Stopping." >&2; exit 1
fi
if [[ ${1:-} == --patch-only ]]; then exit 0; fi
out=out-0.7-plasma
if [[ ! -f $out/private.vrf ]]; then out=out-0.7; fi
[[ -s $out/private.vrf ]] || { echo "Missing private.vrf"; exit 1; }
stage=$(mktemp -d "$PWD/$out/.audio-XXXXXX")
trap 'rm -rf -- "$stage"' EXIT
VM_RAMFS="$PWD/$out/private.vrf" VM_PI_KERNEL_ONLY="$stage/kernel8.img" bash build-pi-browser.sh
sh check-pi-bios.sh
test -s "$stage/kernel8.img"
mv -T "$stage/kernel8.img" "$out/kernel8-audio.img"
echo "Private Pi kernel: $PWD/$out/kernel8-audio.img"
