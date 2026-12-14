#!/bin/sh
# Build a disposable 16 MiB filesystem image. Never use a physical device.
set -eu
[ "$#" -eq 2 ] || [ "$#" -eq 3 ] || { echo "usage: $0 disk.ext4 app-hello.elf [--multi|--wide|--wide-window]" >&2; exit 2; }
mode=${3:-}
[ -z "$mode" ] || [ "$mode" = --multi ] || [ "$mode" = --wide ] || [ "$mode" = --wide-window ] || exit 2
out=$1
elf=$2
case "$out" in /dev/*) echo 'refusing physical device' >&2; exit 2;; esac
[ ! -e "$out" ] || [ -f "$out" ] || exit 2
[ ! -L "$out" ] || exit 2
# Exact narrow feature profile, independent of host mke2fs defaults.
if [ -z "$mode" ] && command -v mke2fs >/dev/null 2>&1; then
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT HUP INT TERM
    mkdir -p "$tmp/root/bin"
    cp "$elf" "$tmp/root/bin/hello"
    printf 'VibeMach EXT4 storage OK\n' > "$tmp/root/hello.txt"
    python3 -c 'import sys;open(sys.argv[1],"wb").write(bytes(i%251 for i in range(12345)))' "$tmp/root/pattern.bin"
    python3 -c 'import sys;open(sys.argv[1],"wb").write(b"VibeMach persistent storage".ljust(63,b" ")+b"\n")' "$tmp/root/persist.txt"
    # mke2fs config deliberately disables modern unsupported format features.
    cat > "$tmp/mke2fs.conf" <<'CONF'
[defaults]
 base_features = has_journal,extent,filetype,sparse_super,large_file
 default_mntopts = acl,user_xattr
 blocksize = 4096
 inode_size = 256
 inode_ratio = 16384
[fs_types]
 ext4 = {
  features = has_journal,extent,filetype,sparse_super,large_file
 }
CONF
    truncate -s 0 "$out"
    truncate -s 16M "$out"
    MKE2FS_CONFIG="$tmp/mke2fs.conf" mke2fs -q -F -t ext4 -b 4096 -I 256 -m 0 -E lazy_itable_init=0,lazy_journal_init=0 -d "$tmp/root" "$out"
    if command -v e2fsck >/dev/null 2>&1; then e2fsck -fn "$out"; fi
else
    # Use libext2fs-dev for deterministic multigroup fixtures or as a fallback.
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT HUP INT TERM
    ${CC:-cc} -D_DEFAULT_SOURCE -O2 "$(dirname "$0")/make-fixture.c" -lext2fs -lcom_err -o "$tmp/gen"
    "$tmp/gen" "$out" "$elf" ${mode:+"$mode"}
fi
