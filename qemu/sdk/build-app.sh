#!/bin/sh
# Build a native ARM64 ELF from one C translation unit, without kernel rebuild.
set -eu
if [ "$#" -ne 2 ]; then echo "Usage: $0 source.c output.elf" >&2; exit 2; fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
abi=$root/native/services-qemu
lib=$root/prebuilt/v$(cat "$root/VERSION")
if [ -f "$root/build/services-qemu/crt-arm64.o" ]; then lib=$root/build/services-qemu; fi
if [ -n "${CROSS_COMPILE:-}" ]; then
    cc=${CROSS_COMPILE}gcc; ld=${CROSS_COMPILE}ld; target=
elif command -v aarch64-linux-gnu-gcc >/dev/null; then
    cc=aarch64-linux-gnu-gcc; ld=aarch64-linux-gnu-ld; target=
else
    cc=clang; ld=ld.lld; target=--target=aarch64-none-elf
fi
for f in crt-arm64.o libvibe.a libvibeui.a; do test -f "$lib/$f" || { echo "Missing SDK file $lib/$f" >&2; exit 1; }; done
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"$cc" $target -mcpu=cortex-a53 -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -Wall -Wextra -Werror -I"$root/sdk/include" -I"$abi" -c "$1" -o "$tmp/app.o"
"$ld" -nostdlib -T "$abi/abi/user.ld" -z max-page-size=4096 "$tmp/app.o" "$lib/crt-arm64.o" "$lib/libvibe.a" "$lib/libvibeui.a" -o "$2"
