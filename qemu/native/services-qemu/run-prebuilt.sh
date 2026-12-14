#!/bin/sh
# Validate the shipped ARM64 binaries, on temporary disk images only.
set -eu
export LC_ALL=C
project=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$project"
version=$(cat VERSION)
p=prebuilt/v$version
qemu=${QEMU:-qemu-system-aarch64}
export QEMU_CORES=4 QEMU_MEMORY=128M
for tool in "$qemu" python3 e2fsck debugfs sha256sum; do command -v "$tool" >/dev/null || { echo "Missing required tool: $tool" >&2; exit 1; }; done
(cd "$p" && sha256sum -c SHA256SUMS)
if [ "${1:-}" = --bulk ]; then
    python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --bulk
    exit 0
elif [ "${1:-}" = --file ]; then
    python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --file
    printf '[FILE] PASS VibeMach %s focused guest and Linux filesystem checks\n' "$version"
    exit 0
elif [ "${1:-}" = --posix ]; then
    python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --posix
    printf '[POSIX] PASS VibeMach %s focused guest and Linux filesystem checks\n' "$version"
    exit 0
elif [ "${1:-}" = --multi ]; then
    python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk-multi.ext4" --multi "$p"
    printf '[MULTI] PASS VibeMach %s focused guest and Linux filesystem checks\n' "$version"
    exit 0
elif [ "${1:-}" = --wide ]; then
    python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk-wide.ext4.gz" --wide
    printf '[WIDE] PASS VibeMach %s focused guest and Linux filesystem checks\n' "$version"
    exit 0
elif [ "$#" -ne 0 ]; then
    echo "Usage: $0 [--bulk|--file|--posix|--multi|--wide]" >&2
    exit 2
fi
python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --bulk
python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk.ext4" "$p"
python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --file
python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --posix
python3 native/services-qemu/qemu-test.py "$qemu" "$p/io-cancel-test.img" "$p/disk.ext4" --cancel
python3 native/services-qemu/bio-test.py "$qemu" "$p/bio-test.img"
sh native/services-qemu/check-crash.sh "$p"
python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk-multi.ext4" --multi "$p"
python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk-wide.ext4.gz" --wide
for name in meta-large meta-fragmented meta-clean multi-cross multi-clean range-large range-clean tree-links tree-clean symlinks symlink-clean; do e2fsck -fn "$p/$name.ext4"; done
for memory in 128M 512M; do
    for cores in 1 2 4; do
        for iteration in 1 2; do
            QEMU_CORES=$cores QEMU_MEMORY=$memory python3 native/services-qemu/qemu-test.py "$qemu" "$p/kernel.img" "$p/disk.ext4" --smoke
            echo "[MATRIX] PASS $cores CPUs $memory run $iteration"
        done
    done
done
printf '[ALL] PASS VibeMach %s QEMU + Linux filesystem checks\n' "$version"
