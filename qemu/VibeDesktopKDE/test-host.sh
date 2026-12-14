#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VIBEMACH_ROOT:-$(CDPATH= cd -- "$here/.." && pwd)}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fno-builtin ${SANITIZE_FLAGS:-} -I"$root/sdk/include" -I"$root/native/services-qemu" "$here/test-desktop.c" -o "$tmp/test-desktop"
"$tmp/test-desktop" "$here/desktop.elf" "${1:-$tmp/preview.ppm}" "${2:-$tmp/terminal.ppm}"

${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -fno-builtin ${SANITIZE_FLAGS:-} -I"$root/native/services-qemu" "$here/test-gpu.c" -o "$tmp/test-gpu"
"$tmp/test-gpu"
