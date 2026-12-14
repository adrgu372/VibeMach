#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Build a clean SD disk as a regular file. Do not pass a block device.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
variant=branded
case ${1:-} in --tested) variant=tested; shift;; --safe) variant=safe; shift;; esac
out=${1:-"$PWD/VibeMach-Zero2W-SD.img"}
[[ $# -le 1 ]] || { echo 'Usage: build-sd.sh [--tested|--safe] [output.img]' >&2; exit 2; }
[[ ! -e "$out" && ! -L "$out" && "$out" == *.img ]] || { echo 'Output must be a new regular .img file.' >&2; exit 1; }
for t in curl mkfs.fat fsck.fat mcopy mmd mdir python3 sha256sum truncate cmp; do command -v "$t" >/dev/null || { echo "Missing $t" >&2; exit 1; }; done
(cd "$here" && sha256sum -c SHA256SUMS --quiet)
outdir=$(cd -- "$(dirname -- "$out")" && pwd)
out="$outdir/$(basename -- "$out")"
work=$(mktemp -d "$outdir/.vibemach-build.XXXXXX"); trap 'rm -rf -- "$work"' EXIT
stage="$work/files"; mkdir -p "$stage/overlays" "$stage/firmware" "$stage/VIBEDATA" "$stage/VIBESSH"
boot_ref=${VIBE_BOOT_REF:-1.20250915}
radio_ref=${VIBE_WIFI_REF:-28bad1e}
boot_base="https://raw.githubusercontent.com/raspberrypi/firmware/$boot_ref/boot"
radio_base="https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/$radio_ref/debian/config/brcm80211/brcm"
fetch(){ local base=$1 localdir=$2 file=$3 dest=$4; if [[ -n "$localdir" && -s "$localdir/$file" ]]; then cp -L -- "$localdir/$file" "$dest"; else curl -fL --retry 2 --connect-timeout 15 --max-time 120 "$base/$file" -o "$dest"; fi; test -s "$dest"; }
for f in bootcode.bin start.elf fixup.dat bcm2710-rpi-zero-2-w.dtb overlays/disable-bt.dtbo LICENCE.broadcom COPYING.linux; do
 fetch "$boot_base" "${VIBE_BOOT_FW_DIR:-}" "$f" "$stage/$f"
done
for f in brcmfmac43436-sdio.bin brcmfmac43436-sdio.txt brcmfmac43436-sdio.clm_blob; do
 fetch "$radio_base" "${VIBE_WIFI_FW_DIR:-}" "$f" "$stage/firmware/$f"
done
python3 - "$stage" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
for fn,lo,hi in [('bootcode.bin',10000,1000000),('start.elf',1000000,10000000),('fixup.dat',100,100000),('bcm2710-rpi-zero-2-w.dtb',1000,2000000),('overlays/disable-bt.dtbo',100,2000000),('firmware/brcmfmac43436-sdio.bin',65536,600*1024),('firmware/brcmfmac43436-sdio.txt',80,16*1024),('firmware/brcmfmac43436-sdio.clm_blob',64,65535)]:
 b=(p/fn).read_bytes()
 if not lo<=len(b)<=hi or b.lstrip().lower().startswith((b'<!doctype',b'<html',b'404:')): raise SystemExit('Invalid or unexpected firmware: '+fn)
 if fn.endswith('.dtb') or fn.endswith('.dtbo'):
  if b[:4]!=bytes.fromhex('d00dfeed'): raise SystemExit('Invalid device tree: '+fn)
 if fn.endswith('.txt') and b'=' not in b: raise SystemExit('Invalid NVRAM: '+fn)
PY
case "$variant" in branded) image=vibepi8.img;; tested) image=vibepi8-tested.img;; safe) image=vibepi8-safe.img;; esac
cp "$here/boot/$image" "$stage/vibepi8.img"
# Keep a matched Zero 2 W DTB explicit.
sed '/^\[all\]/i device_tree=bcm2710-rpi-zero-2-w.dtb' "$here/boot/config.txt" > "$stage/config.txt"
printf 'VibeMach Pi Zero 2 W / %s\nBoard firmware: %s\nRadio firmware: %s\nExternal firmware retains upstream licenses. Local files, if specified, override download.\n' "$variant" "$boot_base" "$radio_base" > "$stage/FIRMWARE.txt"
part="$work/partition.img"; truncate -s 128M "$part"
mkfs.fat -F 32 -s 1 -h 2048 -n VIBEPI "$part"
for d in overlays firmware VIBEDATA VIBESSH; do mmd -i "$part" "::/$d"; done
while IFS= read -r -d '' f; do
 rel=${f#"$stage/"}; mcopy -i "$part" "$f" "::/$rel"
done < <(find "$stage" -type f -print0 | sort -z)
fsck.fat -n "$part"
while IFS= read -r -d '' f; do
 rel=${f#"$stage/"}; tmp="$work/readback"; rm -f "$tmp"; mcopy -i "$part" "::/$rel" "$tmp"; cmp "$f" "$tmp"
done < <(find "$stage" -type f -print0 | sort -z)
python3 "$here/assemble.py" "$part" "$work/disk.img"
ln -- "$work/disk.img" "$out"
(cd "$outdir"; sha256sum "$(basename -- "$out")" > "$(basename -- "$out").sha256")
printf '\nImage created: %s\nNo physical disk was modified. Use GNOME Disks or Raspberry Pi Imager to write to a spare SD.\n' "$out"
