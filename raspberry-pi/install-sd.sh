#!/usr/bin/env bash
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
card=${1:-/media/$USER/VIBEPI}
key=${2:-}
fail(){ printf 'ERROR: %s\n' "$*" >&2; exit 1; }
for t in findmnt python3 cmp sha256sum; do command -v "$t" >/dev/null || fail "Missing $t"; done
[[ $(findmnt -rn --mountpoint "$card" -o FSTYPE) == vfat ]] || fail "Not a mounted FAT card: $card"
[[ -w "$card" && -s "$card/config.txt" && -s "$card/bootcode.bin" && -s "$card/start.elf" && -s "$card/vibepi8.img" ]] || fail 'Expected existing VIBEPI boot card; do not format it.'
grep -Eq '^[[:space:]]*kernel[[:space:]]*=[[:space:]]*vibepi8\.img[[:space:]]*$' "$card/config.txt" || fail 'Unexpected boot config'
(cd "$here" && sha256sum -c SHA256SUMS --quiet) || fail 'Package integrity failure'
if [[ -z "$key" && -f "$HOME/.ssh/vibepi_ed25519.pub" ]]; then key="$HOME/.ssh/vibepi_ed25519.pub"; fi
if [[ -z "$key" && -f "$HOME/.ssh/id_ed25519.pub" ]]; then key="$HOME/.ssh/id_ed25519.pub"; fi
if [[ -n "$key" ]]; then [[ -r "$key" ]] || fail "Cannot read public key: $key"; fi
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
# Prepare all firmware before replacing the running boot image. Local trusted files
# can be supplied with VIBE_FW_DIR; never substitute 43436s/43430 firmware.
for suffix in bin txt clm_blob; do
 f=brcmfmac43436-sdio.$suffix
 if [[ -n ${VIBE_FW_DIR:-} && -s "$VIBE_FW_DIR/$f" ]]; then
   cp -L "$VIBE_FW_DIR/$f" "$work/$f"
 elif [[ -s "$card/firmware/$f" ]]; then
   cp "$card/firmware/$f" "$work/$f"
 else
   command -v curl >/dev/null || fail 'Install curl first (sudo apt install curl)'
   ok=0
   for ref in 28bad1e trixie bookworm bullseye; do
     url="https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/$ref/debian/config/brcm80211/brcm/$f"
     if curl --fail --silent --show-error --location --retry 1 --connect-timeout 8 --max-time 60 "$url" -o "$work/$f"; then ok=1; printf 'Fetched %s from %s\n' "$f" "$ref"; break; fi
   done
   [[ $ok == 1 ]] || fail "Firmware unavailable: $f (set VIBE_FW_DIR to the three trusted firmware files). Kernel unchanged."
 fi
done
python3 - "$work" "$key" "$card" <<'PY'
import sys, pathlib, os, base64, struct
w=pathlib.Path(sys.argv[1]); key=sys.argv[2]; c=pathlib.Path(sys.argv[3]); stem='brcmfmac43436-sdio.'
for ext,lo,hi in [('bin',65536,600*1024),('txt',80,16*1024),('clm_blob',64,65535)]:
    p=w/(stem+ext); b=p.read_bytes()
    if not lo<=len(b)<=hi or b.lstrip().lower().startswith((b'<!doctype',b'<html',b'404:')): raise SystemExit('Invalid firmware file: '+p.name)
    if ext=='txt' and b'=' not in b: raise SystemExit('Invalid NVRAM text')
if key or (c/'VIBESSH/authorized_keys').is_file():
    src=pathlib.Path(key) if key else c/'VIBESSH/authorized_keys'
    fields=src.read_bytes().strip().split()
    if len(fields)<2 or fields[0]!=b'ssh-ed25519': raise SystemExit('Use an Ed25519 public key (.pub) only')
    blob=base64.b64decode(fields[1],validate=True)
    if len(blob)!=51 or blob[:19]!=struct.pack('>I',11)+b'ssh-ed25519'+struct.pack('>I',32): raise SystemExit('Invalid Ed25519 public key')
    (w/'authorized_keys').write_bytes(b'ssh-ed25519 '+fields[1]+b'\n')
    h=c/'VIBESSH/hostseed.bin'; seed=h.read_bytes() if h.is_file() else os.urandom(32)
    if len(seed)!=32 or not any(seed): raise SystemExit('Invalid existing SSH host seed')
    (w/'hostseed.bin').write_bytes(seed)
PY
printf 'Installing to mounted card: %s\n' "$card"
mkdir -p "$card/firmware" "$card/VIBEDATA" "$card/VIBESSH"
# Retain the proven diagnostic kernel and existing documents.
if [[ ! -e "$card/vibepi8-before-desktop.bak" ]]; then cp "$card/vibepi8.img" "$card/vibepi8-before-desktop.bak"; fi
cp "$here/boot/vibepi8-0.1.4.img" "$card/vibepi8-0.1.4.bak"
for suffix in bin txt clm_blob; do f=brcmfmac43436-sdio.$suffix; cp "$work/$f" "$card/firmware/$f.tmp"; cmp "$work/$f" "$card/firmware/$f.tmp"; mv -f "$card/firmware/$f.tmp" "$card/firmware/$f"; done
if [[ -f "$work/authorized_keys" ]]; then
  for f in authorized_keys hostseed.bin; do cp "$work/$f" "$card/VIBESSH/$f.tmp"; cmp "$work/$f" "$card/VIBESSH/$f.tmp"; mv -f "$card/VIBESSH/$f.tmp" "$card/VIBESSH/$f"; done
  echo 'SSH public key and persistent host key installed. No client private key copied.'
else
  echo 'No Ed25519 public key found. Desktop/Wi-Fi installed; SSH cannot be enabled until key setup.'
fi
bash "$here/update-sd.sh" "$card"
