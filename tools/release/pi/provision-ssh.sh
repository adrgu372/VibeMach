#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Provision an individual device. Never copy a private client key.
set -euo pipefail
card=${1:-/media/$USER/VIBEPI}; pub=${2:-$HOME/.ssh/vibepi_ed25519.pub}
[[ $(findmnt -rn --mountpoint "$card" -o FSTYPE) == vfat && -s "$card/vibepi8.img" && -w "$card" ]] || { echo 'Expected a mounted VibeMach/VibePi card.' >&2; exit 1; }
python3 - "$card" "$pub" <<'PY'
import base64, os, struct, sys
from pathlib import Path
card=Path(sys.argv[1]); pub=Path(sys.argv[2]); fields=pub.read_bytes().strip().split()
if len(fields)<2 or fields[0]!=b'ssh-ed25519': raise SystemExit('Provide only a valid Ed25519 public key (.pub).')
blob=base64.b64decode(fields[1],validate=True)
if len(blob)!=51 or blob[:19]!=struct.pack('>I',11)+b'ssh-ed25519'+struct.pack('>I',32): raise SystemExit('Invalid public key.')
d=card/'VIBESSH'; d.mkdir(exist_ok=True)
seed=d/'hostseed.bin'
if seed.exists():
 b=seed.read_bytes()
 if len(b)!=32 or not any(b): raise SystemExit('Invalid existing host seed; investigate before replacing.')
else:
 tmp=d/'hostseed.bin.new'; tmp.write_bytes(os.urandom(32)); tmp.replace(seed)
key=d/'authorized_keys'; value=b'ssh-ed25519 '+fields[1]+b'\n'
if key.exists() and key.read_bytes()!=value: raise SystemExit('A different authorized key already exists; back it up and remove it explicitly before provisioning a new one.')
tmp=d/'authorized_keys.new'; tmp.write_bytes(value);tmp.replace(key)
print('Device-specific host seed and public authorized key installed; no private client key copied.')
PY
sync
