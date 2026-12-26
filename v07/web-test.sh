#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
dest=${1:?Supply a new output directory}
dest=$(realpath -m "$dest")
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
unset VM_RAMFS VM_BUILD_VERSION
sh v07/bridge.sh
bash browser-port/native/build-browser.sh
bash build-cssfix-kernel.sh "$D"
mkdir -p "$D"/{developer-full,browser-port/native/tests}
ln -s "$PWD/developer-full/disk-template.ext4" "$D/developer-full/"
cp "$D/kernel.img" "$D/developer-full/"
(cd "$D/developer-full"; sha256sum kernel.img disk-template.ext4 > SHA256SUMS)
cp browser-port/native/run.py "$D/browser-port/native/"
cp browser-port/native/tests/qemu-regression.py "$D/browser-port/native/tests/"
ln -s "$PWD/browser-port/browser-fixtures" "$D/browser-port/"
ln -s "$PWD/browser-port/native/vibeweb-browser.elf" "$D/browser-port/native/"
python3 "$D/browser-port/native/tests/qemu-regression.py" --out "$dest" --only compositing,paint,js,webapi,heavy,heavy-relative
