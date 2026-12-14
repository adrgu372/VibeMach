#!/bin/sh
set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d);trap 'rm -rf "$tmp"' EXIT
${CC:-cc} -O1 -g -Wall -Wextra -Wno-misleading-indentation ${SANITIZE_FLAGS:-} dhcp-test.c -o "$tmp/dhcp"
"$tmp/dhcp"
${CC:-cc} -O1 -g -Wall -Wextra ${SANITIZE_FLAGS:-} v3d/packet-test.c -o "$tmp/v3d"
"$tmp/v3d"
${CC:-cc} -O1 -g ${SANITIZE_FLAGS:-} -I. -Isdk/include -Idesktop desktop/test-desktop.c -o "$tmp/desktop"
"$tmp/desktop"
"$tmp/desktop" 720
${CC:-cc} -O1 -g ${SANITIZE_FLAGS:-} -I. screen-test.c screen.c -o "$tmp/screen"
"$tmp/screen"
