#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
archive=VibeMach-0.6.1-Source.zip
echo "c9e7ea04a56938043ef21dcdc6854c2f9caa74b48a2125ba5179a4118f7a19d0  $archive" | sha256sum -c -
target=VibeMach-0.7-preview
mkdir "$target"
printf "%s\n" "*" > "$target/.gitignore"
unzip -q "$archive" -d "$target"
cd "$target/VibeMach-0.6.1"
patch -p1 --fuzz=0 --batch --forward < ../../v07/engine.patch
bash ../../v07/platform.sh
bash ../../v07/audio.sh --patch-only
mkdir v07
cp ../../v07/*.{c,py,sh,h} v07/
cp ../../v07/{platform,audio}.patch v07/
echo "Prepared $PWD"
if (( $# )); then bash v07/build.sh "$@"; fi
