#!/usr/bin/env bash
# Upgrade an existing VibePi card. No partitioning, formatting or downloads.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
card=${1:-/media/$USER/VIBEPI}
mode=${2:-fast}
fail(){ printf 'ERROR: %s\n' "$*" >&2; exit 1; }
for t in findmnt cmp sha256sum sed; do command -v "$t" >/dev/null || fail "Missing $t"; done
[[ $(findmnt -rn --mountpoint "$card" -o FSTYPE) == vfat ]] || fail "Not a mounted FAT card: $card"
[[ -w "$card" && -s "$card/config.txt" && -s "$card/bootcode.bin" && -s "$card/start.elf" && -s "$card/vibepi8.img" ]] || fail 'Expected existing VIBEPI card (no formatting performed)'
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
copy_checked(){ cp -- "$1" "$2.new"; cmp -- "$1" "$2.new"; sync; mv -f -- "$2.new" "$2"; cmp -- "$1" "$2"; }
case "$mode" in
 --rollback|rollback)
   [[ -s "$card/vibepi8-0.2.bak" && -s "$card/config-0.2.bak" ]] || fail 'No saved 0.2 backup on this card'
   copy_checked "$card/vibepi8-0.2.bak" "$card/vibepi8.img"
   copy_checked "$card/config-0.2.bak" "$card/config.txt"
   sync; echo 'Previous kernel and HDMI configuration restored.'; exit 0;;
 fast) image="$here/boot/vibepi8.img";;
 --safe|safe) image="$here/boot/vibepi8-safe.img";;
 *) fail 'Usage: update-sd.sh /media/USER/VIBEPI [fast|--safe|--rollback]';;
esac
(cd "$here" && sha256sum -c SHA256SUMS --quiet) || fail 'Package integrity failure'
grep -Eq '^[[:space:]]*kernel[[:space:]]*=[[:space:]]*vibepi8\.img[[:space:]]*$' "$card/config.txt" || fail 'Unexpected boot config'
if [[ ! -e "$card/vibepi8-0.2.bak" ]]; then copy_checked "$card/vibepi8.img" "$card/vibepi8-0.2.bak"; fi
if [[ ! -e "$card/config-0.2.bak" ]]; then copy_checked "$card/config.txt" "$card/config-0.2.bak"; fi
# Preserve unrelated settings (including ARM64, UART, GPU memory, overlays).
sed -E '/^[[:space:]]*(hdmi_group|hdmi_mode|disable_overscan|max_framebuffer_width|max_framebuffer_height|framebuffer_width|framebuffer_height|hdmi_force_mode)[[:space:]]*=/d' "$card/config.txt" > "$work/config.txt"
cat >> "$work/config.txt" <<'CFG'

[all]
# VibePi Desktop 0.2.1: native 1080p HDMI timing, no overscan.
hdmi_group=1
hdmi_mode=16
disable_overscan=1
max_framebuffer_width=1920
max_framebuffer_height=2160
CFG
copy_checked "$image" "$card/vibepi8.img"
copy_checked "$work/config.txt" "$card/config.txt"
sync
for suffix in bin txt clm_blob; do
  [[ -s "$card/firmware/brcmfmac43436-sdio.$suffix" ]] || printf 'WARNING: missing Wi-Fi firmware %s\n' "$suffix" >&2
done
printf 'Installed 0.2.1 (%s). Documents, Wi-Fi firmware and SSH keys preserved.\n' "$mode"
printf 'Fallback without MMU: bash %s/update-sd.sh %s --safe\n' "$here" "$card"
printf 'Rollback: bash %s/update-sd.sh %s --rollback\n' "$here" "$card"
