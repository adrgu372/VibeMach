#!/bin/bash
set -euo pipefail
file="$(dirname "$0")/platform.patch"
python3 -c 'from PIL import ImageFont' || { echo 'Install python3-pil first.' >&2; exit 1; }
if patch -p1 --dry-run --silent --forward --batch --fuzz=0 < "$file" >/dev/null; then
    patch -p1 --forward --batch --fuzz=0 < "$file"
elif ! patch -p1 --dry-run --silent --force --reverse --fuzz=0 < "$file"; then
    echo "Source differs from the supported preview. No patch applied." >&2
    exit 1
fi
