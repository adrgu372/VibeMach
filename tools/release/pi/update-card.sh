#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
card=${1:-/media/$USER/VIBEPI}; mode=${2:-branded}
case $mode in branded) image=vibepi8.img;; --tested|tested) image=vibepi8-tested.img;; --safe|safe) image=vibepi8-safe.img;; *) echo 'Usage: update-card.sh MOUNTPOINT [--tested|--safe]' >&2; exit 2;; esac
[[ $(findmnt -rn --mountpoint "$card" -o FSTYPE) == vfat && -s "$card/vibepi8.img" && -s "$card/config.txt" && -s "$card/start.elf" && -w "$card" ]] || { echo 'Expected a mounted existing VibeMach/VibePi FAT boot card.' >&2; exit 1; }
(cd "$here" && sha256sum -c SHA256SUMS --quiet)
if [[ ! -e "$card/vibepi8-before-vibemach.bak" ]]; then cp -- "$card/vibepi8.img" "$card/vibepi8-before-vibemach.bak"; fi
cp -- "$here/boot/$image" "$card/vibepi8.img.new"; cmp "$here/boot/$image" "$card/vibepi8.img.new"; sync; mv -f -- "$card/vibepi8.img.new" "$card/vibepi8.img"; sync
printf 'Installed %s. Existing firmware, config, documents and SSH keys preserved.\n' "$image"
