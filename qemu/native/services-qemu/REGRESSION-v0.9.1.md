# VibeMach Native v0.9.1 — EXT4 transaction stage B (QEMU only)

Based on user-validated v0.9. No Raspberry Pi/FAT32 changes. The kernel uses an
original, deliberately narrow JBD2 writer, not a Linux kernel import. Reference:
https://docs.kernel.org/filesystems/ext4/journal.html

Use ONLY a disposable copy of the bundled 16 MiB private filesystem image.
Do not use a physical disk or any valuable filesystem. Not general EXT4 RW.

## Run (Linux)

From the extracted archive root:

```sh
cp native/meta-qemu/prebuilt/disk.ext4 test091.ext4
qemu-system-aarch64 -accel tcg,thread=multi \
 -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 \
 -smp 4 -m 128M -nographic -monitor none \
 -global virtio-mmio.force-legacy=false \
 -drive file=test091.ext4,format=raw,if=none,id=vd0,cache=writeback \
 -device virtio-blk-device,drive=vd0 \
 -kernel native/meta-qemu/prebuilt/kernel.img
```

At `vm>`:

```
mount
create /disk/new.txt Salut VibeMach JBD2
touch /disk/empty
ls /disk
cat /disk/new.txt
create /disk/new.txt duplicate
sync
exit
```

Expect `created and committed` twice and `error -17` for duplicate. The new
file contains exactly the given text (no newline is automatically appended).
Reboot without copying the disk again, then inspect the files. When QEMU is
stopped, run `e2fsck -fn test091.ext4` (must exit 0) and
`debugfs -R 'cat /new.txt' test091.ext4`.

## Independent journal recovery test (no QEMU needed)

```sh
native/meta-qemu/check-crash.sh native/meta-qemu/prebuilt/crash
```

The script copies three prebuilt crash fixtures into a temporary directory,
invokes `e2fsck -E journal_only` on each copy (no general repair), then requires
`e2fsck -fn` to return 0 and checks whether `/new.txt` exists and has the expected
contents. Before commit the file must not exist; after durable commit and
partial checkpoint it must contain `transaction OK` (plus newline). The script
also checks a clean host-created image. All fixtures are 16 MiB raw images.
External replay has NOT been executed in the build environment.

## Implementation scope

- Fixture generator zeros bg_itable_unused and uninitialized flags. Mount
  checks the unsupported group flags/counts; dirty EXT4 is rejected.
- Private one-group 4KiB format, <=4096 blocks/inodes, 256-byte inodes,
  unchecksummed metadata, inline written extents, contiguous internal journal.
  Audit of block ownership, allocation bitmaps, free counts and directory count.
- Allocate inode and optionally a single data block, insert a root directory
  record using slack, update inode/block bitmaps and free counts.
- One synchronous transaction with at most seven afterimages. JBD2 v2 superblock
  with no optional journal features, big-endian descriptors, tags, UUID, escape,
  commit and sequence. Flush at protocol boundaries, recovery flag before log
  publication, checkpoint only after commit, clean log then clear recovery bit.
- Fixed-file overwrite remains restricted to `/disk/persist.txt` (64 bytes).
  New files are read-only after creation, at most 128 bytes via syscall 52
  (shell line limit 127). Existing names are not overwritten. Root only, no
  directory growth, unlink, rename, mkdir, truncate, multi-group allocation,
  journal checksums, revokes, or guest-side replay. Dirty media stays unmounted;
  use Linux journal recovery on a COPY until in-kernel replay is implemented.
- Global scheduler lock still serializes storage; no async I/O or multicore
  write stress validated. I/O error fences further writes; no power-cut guarantee
  beyond the stated model (atomic sectors and honored flush).

## Build and tests

From extracted root with GNU AArch64 cross tools, Python 3, host compiler,
`mke2fs`, `e2fsck` and `debugfs` (libext2fs generator fallback available):

```sh
make -f native/meta-qemu/Makefile all host-test storage-test persist-test tx-test
make -f native/meta-qemu/Makefile test
```

Host: previous dispatch/page/VFS/EXT4/persist tests passed, 310 simulated cuts
(180 old, 130 new) across every write/flush boundary with two models (all issued
sectors durable vs all pending writes lost until FLUSH). A separate narrow
journal decoder in the host test checks exact home-block state excluding journal,
not Linux replay. ASan/UBSan and independent libext2fs file/bitmap checks passed.
QEMU and e2fsck/debugfs unavailable here; guest execution and actual external
replay must be tested separately. The kernel build has the 1 MiB image guard.
