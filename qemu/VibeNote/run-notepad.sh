#!/bin/sh
# VibeMach 0.16.0 native editor. Install only on a separate persistent disk.
set -eu
export LC_ALL=C
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
cd "$root"
if [ ! -f VERSION ] || [ "$(cat VERSION)" != 0.16.0 ]; then
    echo 'Extract VibeNote/ inside the original VibeMach 0.16.0 directory.' >&2
    exit 1
fi
p=prebuilt/v0.16.0
disk=notepad-test.ext4
qemu=${QEMU:-qemu-system-aarch64}
for tool in "$qemu" debugfs e2fsck sha256sum cmp; do
    command -v "$tool" >/dev/null || { echo "Missing required tool: $tool" >&2; exit 1; }
done
(cd "$here" && sha256sum -c SHA256SUMS)
test -f "$p/kernel.img" && test -f "$p/disk.ext4"
# Do not install on a live disk. The source fixture and manual-test.ext4
# are never modified, even during an unsuccessful installation.
if [ -f "$disk" ] && command -v fuser >/dev/null && fuser -s "$disk"; then
    echo "Close the QEMU instance using $disk before running this script." >&2
    exit 1
fi
work=$(mktemp -d "$root/.vibenote-install.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
if [ -f "$disk" ]; then
    source_disk="$disk"
else
    source_disk="$p/disk.ext4"
fi
e2fsck -fn "$source_disk"
# On later runs, keep the same disk (including notes) if the app matches.
if [ -f "$disk" ]; then
    (cd "$work" && debugfs -R 'dump /bin/notepad existing.elf' "$root/$disk") >/dev/null 2>&1 || true
fi
if [ ! -f "$work/existing.elf" ] || ! cmp -s "$here/notepad.elf" "$work/existing.elf"; then
    cp --sparse=always "$source_disk" "$work/disk.ext4"
    cp "$here/notepad.elf" "$work/notepad.elf"
    (
        cd "$work"
        # debugfs can return success for failed commands; the byte-for-byte
        # dump comparison and e2fsck below are mandatory.
        debugfs -w -R 'rm /bin/notepad' disk.ext4 >/dev/null 2>&1 || true
        debugfs -w -R 'write notepad.elf /bin/notepad' disk.ext4
        debugfs -w -R 'set_inode_field /bin/notepad mode 0100755' disk.ext4
        debugfs -R 'dump /bin/notepad verify.elf' disk.ext4
        cmp notepad.elf verify.elf
        e2fsck -fn disk.ext4
    )
    mv "$work/disk.ext4" "$disk"
    echo '[INSTALL] Native ELF installed and verified on notepad-test.ext4'
else
    echo '[INSTALL] Existing editor and notes preserved'
fi
printf '\nAt vm> type: run /disk/bin/notepad\nClick the QEMU window to type. Ctrl+S or F2 saves; Esc returns to shell.\nPersistent guest file: /disk/notepad.txt\n\n'
"$qemu" \
    -accel tcg,thread=multi \
    -M virt,gic-version=2,secure=off,virtualization=off \
    -cpu cortex-a53 -smp 4 -m "${QEMU_MEMORY:-512M}" \
    -display "${QEMU_DISPLAY:-gtk}" -serial mon:stdio \
    -global virtio-mmio.force-legacy=false \
    -device virtio-rng-device -device virtio-gpu-device \
    -device virtio-keyboard-device -device virtio-mouse-device \
    -rtc base=2024-01-02T03:04:05 \
    -kernel "$p/kernel.img" \
    -drive "file=$disk,format=raw,if=none,id=disk0,cache=writeback" \
    -device virtio-blk-device,drive=disk0
