#!/bin/sh
# Rebuild the Full HD kernel and app without changing the original tree.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=${VIBEMACH_ROOT:-$(CDPATH= cd -- "$here/.." && pwd)}
[ "$(cat "$root/VERSION")" = 0.16.0 ]
for cmd in clang ld.lld llvm-objcopy patch python3; do command -v "$cmd" >/dev/null || { echo "Missing $cmd" >&2; exit 1; }; done
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir -p "$work/native" "$work/build/services-qemu" "$work/prebuilt"
cp -a "$root/native/services-qemu" "$work/native/"
cp -a "$root/sdk" "$root/VERSION" "$work/"
ln -s "$root/prebuilt/v0.16.0" "$work/prebuilt/v0.16.0"
cd "$work"
patch -p1 < "$here/kernel.patch"
build=build/services-qemu
p=native/services-qemu
flags='--target=aarch64-none-elf -DVM_VERSION="0.16.0" -mcpu=cortex-a53 -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -Wall -Wextra -Werror -Wno-unused-function -Wno-misleading-indentation -Inative/services-qemu -Inative/services-qemu/abi'
# Explicitly select clang even if GNU cross tools are installed.
build_app() {
 clang --target=aarch64-none-elf -mcpu=cortex-a53 -mstrict-align -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -fno-unwind-tables -fno-asynchronous-unwind-tables -mno-outline-atomics -Os -Wall -Wextra -Werror -Isdk/include -I"$p" -c "$1" -o "$build/sdk-app.o"
 lib=prebuilt/v0.16.0
 ld.lld -nostdlib -T "$p/abi/user.ld" -z max-page-size=4096 "$build/sdk-app.o" "$lib/crt-arm64.o" "$lib/libvibe.a" "$lib/libvibeui.a" -o "$2"
}
build_app "$p/apps/desktop-demo.c" "$build/app-desktop-demo.elf"
python3 "$here/replace-ramfs.py" prebuilt/v0.16.0/initramfs.vrf "$build/app-desktop-demo.elf" "$build/initramfs.vrf"
clang $flags -c "$p/main.c" -o "$build/main.o"
for f in boot worker abi/native_entry; do clang $flags -c "$p/$f.S" -o "$build/$(basename "$f").o"; done
ld.lld -nostdlib -T "$p/abi/user.ld" -z max-page-size=4096 "$build/worker.o" -o "$build/worker.elf"
clang $flags -c "$p/payload.S" -o "$build/payload.o"
ld.lld -nostdlib -T "$p/linker.ld" -z max-page-size=4096 "$build/boot.o" "$build/main.o" "$build/native_entry.o" "$build/payload.o" -o "$build/kernel.elf"
llvm-objcopy -O binary "$build/kernel.elf" "$build/kernel.img"
build_app "$here/desktop.c" "$build/desktop.elf"
cp "$build/kernel.img" "$here/kernel-1080p.img"
cp "$build/desktop.elf" "$here/desktop.elf"
cp "$p/gpu-wire.h" "$p/virtio-gpu.h" "$here/"
(cd "$here" && sha256sum $(awk '{print $2}' SHA256SUMS) > SHA256SUMS.new && mv SHA256SUMS.new SHA256SUMS)
echo '[BUILD] KDE-style Full HD binaries rebuilt; run test-host.sh and validate in QEMU.'
