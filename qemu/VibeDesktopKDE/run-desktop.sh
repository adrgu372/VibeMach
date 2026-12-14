#!/bin/sh
# VibeDesktop 0.3 KDE-style Full HD: separate 1080p kernel and persistent disk.
set -eu
export LC_ALL=C
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
cd "$root"
if [ ! -f VERSION ] || [ "$(cat VERSION)" != 0.16.0 ]; then
    echo 'Extract VibeDesktopKDE/ into the VibeMach 0.16.0 root directory.' >&2
    exit 1
fi
p=prebuilt/v0.16.0
disk=desktop-kde.ext4
qemu=${QEMU:-qemu-system-aarch64}
for tool in "$qemu" debugfs e2fsck sha256sum cmp python3; do
    command -v "$tool" >/dev/null || { echo "Missing required tool: $tool" >&2; exit 1; }
done
(cd "$here" && sha256sum -c SHA256SUMS)
test -f "$here/kernel-1080p.img" && test -f "$p/disk.ext4"
# On first installation copy the editor disk, if present; never modify it.
# Once desktop-kde.ext4 exists, every later run preserves that disk.
if [ -f "$disk" ]; then source_disk="$disk"
elif [ -f desktop-1080p-fast.ext4 ]; then source_disk=desktop-1080p-fast.ext4
elif [ -f desktop-1080p.ext4 ]; then source_disk=desktop-1080p.ext4
elif [ -f desktop-test.ext4 ]; then source_disk=desktop-test.ext4
elif [ -f notepad-test.ext4 ]; then source_disk=notepad-test.ext4
elif [ -f manual-test.ext4 ]; then source_disk=manual-test.ext4
else source_disk="$p/disk.ext4"; fi
if command -v fuser >/dev/null && fuser -s "$source_disk"; then
    echo "Close QEMU using $source_disk before continuing." >&2
    exit 1
fi
work=$(mktemp -d "$root/.vibedesktop-install.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
e2fsck -fn "$source_disk"
if [ -f "$disk" ]; then
    (cd "$work" && debugfs -R 'dump /bin/desktop existing.elf' "$root/$disk") >/dev/null 2>&1 || true
fi
if [ ! -f "$work/existing.elf" ] || ! cmp -s "$here/desktop.elf" "$work/existing.elf"; then
    cp --sparse=always "$source_disk" "$work/disk.ext4"
    cp "$here/desktop.elf" "$work/desktop.elf"
    (
        cd "$work"
        debugfs -w -R 'rm /bin/desktop' disk.ext4 >/dev/null 2>&1 || true
        debugfs -w -R 'write desktop.elf /bin/desktop' disk.ext4
        debugfs -w -R 'set_inode_field /bin/desktop mode 0100755' disk.ext4
        debugfs -R 'dump /bin/desktop verify.elf' disk.ext4
        cmp desktop.elf verify.elf
        e2fsck -fn disk.ext4
    )
    mv "$work/disk.ext4" "$disk"
    echo "[INSTALL] Verified ELF installed on $disk (source: $source_disk)"
else
    echo "[INSTALL] Existing $disk preserved"
fi
printf '\nKDE-style Full HD 1920x1080. At vm> type: run /disk/bin/desktop\nTaskbar: Notes, Files, Terminal, Monitor, Network. Esc or Exit returns to serial shell.\nUse exit in serial shell for clean shutdown. Persistent disk: %s\n\n' "$disk"
python3 "$here/net-launch.py" "$qemu" \
    -accel tcg,thread=multi \
    -M virt,gic-version=2,secure=off,virtualization=off \
    -cpu cortex-a53 -smp 4 -m "${QEMU_MEMORY:-512M}" \
    -display "${QEMU_DISPLAY:-gtk}" -serial mon:stdio \
    -global virtio-mmio.force-legacy=false \
    -device virtio-rng-device -device virtio-gpu-device \
    -device virtio-keyboard-device -device virtio-mouse-device \
    -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 \
    -rtc base=localtime \
    -kernel "$here/kernel-1080p.img" \
    -drive "file=$disk,format=raw,if=none,id=disk0,cache=writeback" \
    -device virtio-blk-device,drive=disk0
