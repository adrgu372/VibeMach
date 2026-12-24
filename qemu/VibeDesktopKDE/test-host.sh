#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VIBEMACH_ROOT:-$(CDPATH= cd -- "$here/.." && pwd)}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fno-builtin ${SANITIZE_FLAGS:-} -I"$root/sdk/include" -I"$root/native/services-qemu" "$here/test-desktop.c" -o "$tmp/test-desktop"
"$tmp/test-desktop" "$here/desktop.elf" "${1:-$tmp/preview.ppm}" "${2:-$tmp/terminal.ppm}"
${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fno-builtin ${SANITIZE_FLAGS:-} -I"$root/sdk/include" -I"$root/native/services-qemu" -I"$here" "$here/test-desktop-resolutions.c" -o "$tmp/test-desktop-resolutions"
"$tmp/test-desktop-resolutions"

${HOST_CC:-cc} -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -fno-builtin ${SANITIZE_FLAGS:-} -I"$root/native/services-qemu" "$here/test-gpu.c" -o "$tmp/test-gpu"
"$tmp/test-gpu"

${HOST_CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function ${SANITIZE_FLAGS:-} -I"$root/native/services-qemu" "$here/test-sound.c" -o "$tmp/test-sound"
"$tmp/test-sound"

python3 "$here/make-video.py" "$tmp/demo.y4m"
${HOST_CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-function ${SANITIZE_FLAGS:-} "$here/test-y4m.c" -o "$tmp/test-y4m"
"$tmp/test-y4m" "$tmp/demo.y4m"
