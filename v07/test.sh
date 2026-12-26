#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
sh v07/bridge.sh
D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
unset VM_RAMFS VM_BUILD_VERSION
bash build-cssfix-kernel.sh "$D"
# Test against a temporary SDK tree so the original release manifest stays intact.
mkdir -p "$D"/{browser-port/sdk,developer-full,source/qemu}
cp browser-port/sdk/test-elf-qemu.py "$D/browser-port/sdk/"
cp source/qemu/VERSION "$D/source/qemu/"
ln -s "$PWD/developer-full/disk-template.ext4" "$D/developer-full/"
cp "$D/kernel.img" "$D/developer-full/"
(cd "$D/developer-full"; sha256sum kernel.img disk-template.ext4 > SHA256SUMS)
probe(){
    unix/out/sdk/vmcc -O2 "$1" -o "$D/test"
    VM_TEST_CPUS=$2 python3 "$D/browser-port/sdk/test-elf-qemu.py" "$D/test" --marker "$3" --log "$D/guest.log" || { tail -30 "$D/guest.log"; exit 1; }
    grep -E 'NEON PASS|SMP PASS|THREAD PASS|CANCEL PASS|RWLOCK' "$D/guest.log"
}
for n in 1 2 4; do probe v07/smp.c "$n" "SMP PASS mask=$(printf %x $(((1<<n)-1)))"; done
probe browser-port/thread-smoke.c 4 'THREAD PASS'
probe v07/posix.c 4 'CANCEL PASS'
python3 v07/test-login.py
