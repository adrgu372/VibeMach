#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
cd "$root"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${HOST_CC:-cc} -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function -fno-builtin -Isdk/include -Inative/services-qemu "$here/test-notepad.c" sdk/src/ui.c -o "$tmp/test-notepad"
"$tmp/test-notepad" "$here/notepad.elf" "${1:-$tmp/preview.ppm}"
