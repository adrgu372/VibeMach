#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Package already built images into distributable boot bundles.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
for t in cc zip sha256sum; do command -v "$t" >/dev/null || { echo "Missing $t" >&2; exit 1; }; done
out="$root/dist"; mkdir -p "$out"
work=$(mktemp -d); trap 'rm -rf -- "$work"' EXIT
q="$work/VibeMach-QEMU-0.16.0"; p="$work/VibeMach-RPi-Zero2W-0.2.2"; mkdir -p "$q/licenses" "$p/boot" "$p/licenses"
cc -O2 -Wall -Wextra -Werror "$root/tools/install-ext4.c" -lext2fs -lcom_err -o "$work/install-ext4"
cp "$root/qemu/VibeDesktopKDE/kernel-1080p.img" "$q/kernel.img"
cp --sparse=always "$root/qemu/prebuilt/v0.16.0/disk.ext4" "$q/disk.ext4"
"$work/install-ext4" "$q/disk.ext4" "$root/qemu/VibeDesktopKDE/desktop.elf"
if command -v e2fsck >/dev/null; then e2fsck -fn "$q/disk.ext4"; fi
cp "$root/qemu/VibeDesktopKDE/net-launch.py" "$q/"
cp "$root/tools/release/qemu/"* "$q/"
cp "$root/tools/release/pi/"* "$p/"
cp "$root/tools/assemble-mbr.py" "$p/assemble.py"
cp "$root/raspberry-pi/boot/vibepi8.img" "$p/boot/"
cp "$root/raspberry-pi/boot/vibepi8-safe.img" "$p/boot/"
cp "$root/raspberry-pi/boot/vibepi-config.txt" "$p/boot/config.txt"
cp "$root/raspberry-pi/checkpoints/vibepi8-0.2.2-tested.img" "$p/boot/vibepi8-tested.img"
for d in "$q" "$p"; do cp "$root/LICENSE" "$root/NOTICE.md" "$d/"; cp "$root/legacy/VibeOS-original/LICENSE" "$d/licenses/VibeOS-MIT.txt"; done
cp "$root/qemu/VibeDesktopKDE/GLYPH-LICENSE.txt" "$q/licenses/"
cp "$root/raspberry-pi/GLYPH-LICENSE.txt" "$p/licenses/"
cp "$root/raspberry-pi/ssh/LICENCE.md" "$p/licenses/Monocypher-LICENCE.md"
cp "$root/raspberry-pi/wifi-usb/LICENSE" "$p/licenses/wifi-usb-LICENSE.txt"
for d in "$q" "$p"; do
 (cd "$d"; find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS; sha256sum -c SHA256SUMS --quiet)
 (cd "$work"; zip -q -r "$work/$(basename "$d").zip" "$(basename "$d")")
 mv "$work/$(basename "$d").zip" "$out/"
done
cp "$p/boot/vibepi8.img" "$out/VibeMach-RPi-0.2.2.img"
cp "$p/boot/vibepi8-tested.img" "$out/VibeMach-RPi-0.2.2-tested.img"
(cd "$out"; sha256sum *.zip *.img > SHA256SUMS; sha256sum -c SHA256SUMS --quiet)
printf 'Release assets created in %s\n' "$out"
