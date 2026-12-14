#!/bin/sh
# Test only disposable copies; never operate on physical disks.
set -eu
export LC_ALL=C
[ "$#" = 1 ] || { echo "usage: $0 directory-containing-tx-fixtures" >&2; exit 2; }
base=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
command -v e2fsck >/dev/null
command -v debugfs >/dev/null
e2fsck -fn "$base/tx-clean.ext4"
for phase in uncommitted committed checkpoint; do
    cp "$base/tx-crash-$phase.ext4" "$tmp/$phase.ext4"
    rc=0
    e2fsck -p -E journal_only "$tmp/$phase.ext4" || rc=$?
    [ "$rc" -le 1 ] || { echo "recovery failed: $phase ($rc)" >&2; exit 1; }
    e2fsck -fn "$tmp/$phase.ext4"
    text=$(debugfs -R 'cat /new.txt' "$tmp/$phase.ext4" 2>/dev/null)
    if [ "$phase" = uncommitted ]; then
        [ -z "$text" ]
        # Missing path is expected, not a zero-length existing file.
        debugfs -R 'stat /new.txt' "$tmp/$phase.ext4" 2>&1 | grep -q 'File not found'
    else
        [ "$text" = 'transaction OK' ]
    fi
    echo "[EXTERNAL] PASS $phase"
done
