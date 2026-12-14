# VibeMach Native v0.9.2 — EXT4 metadata and recovery (QEMU)

Original ARM64 kernel, based on the QEMU-tested v0.9.1. No changes to the
Raspberry Pi kernel, FAT32 or XNU. Only use disposable copies of the supplied
private EXT4 filesystem, not physical disks or valuable data.

## Run the complete prebuilt test suite (Linux)

From the extracted archive root, install `qemu-system-arm`, `e2fsprogs` and
`python3` if needed. No compiler is required for the prebuilt tests.

```
bash native/meta-qemu/run-automated.sh
```

This runs guest regression, persistence, metadata, reboot and three guest
journal-recovery tests on temporary copies; e2fsck checks the results. It also
runs the independent Linux journal replay tests and checks both host-created
metadata fixtures. The original disk is never modified.

## Interactive boot

```
cp native/meta-qemu/prebuilt/disk.ext4 test092.ext4
qemu-system-aarch64 -accel tcg,thread=multi \
 -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 \
 -smp 4 -m 128M -nographic -monitor none -global virtio-mmio.force-legacy=false \
 -drive file=test092.ext4,format=raw,if=none,id=vd0,cache=writeback \
 -device virtio-blk-device,drive=vd0 -kernel native/meta-qemu/prebuilt/kernel.img
```

At `vm>`:

```
mkdir /disk/work
mkdir /disk/work/sub
create /disk/work/sub/a hello
cp /disk/pattern.bin /disk/work/large
mv /disk/work/sub/a /disk/moved
put /disk/moved updated
truncate /disk/work/large 8192
cat /disk/moved
rmdir /disk/work
rm /disk/work/large
rmdir /disk/work/sub
rmdir /disk/work
rm /disk/moved
sync
exit
```

`rmdir /disk/work` while nonempty must return -39; subsequent commands succeed.
`e2fsck -fn test092.ext4` must exit 0 after QEMU shuts down. Do not repair a
failed test image before collecting logs. Keep the prebuilt original intact.

## Implementation scope

- One group, 4096-byte blocks, 256-byte inodes, <=4096 blocks/inodes; clean
  private feature profile, no metadata or journal checksums, inline extents.
- JBD2 single descriptor, commit, checkpoint, up to 16 distinct full-block
  afterimages; explicit durable flush boundaries. In-kernel replay checks
  format, UUID, targets, unique tags, sequence, flags and superblock/group
  geometry; incomplete uncommitted transactions are discarded. Unknown/invalid
  journals are refused, not repaired. No general replay of arbitrary Linux logs.
- Nested single-block directories, regular files up to 16 KiB, allocation and
  reclamation, create, mkdir, unlink, rmdir, copy, regular-file rename without
  overwrite, whole-file replace (`put`), truncate/zero-extension. Fixed-file
  overwrite of `/disk/persist.txt` remains available. No directory rename,
  directory growth, hardlink operations, arbitrary FD writes, or POSIX timestamps.
  The initial test fixtures are protected from removal/rename/replace.
- VFS reuses tombstoned node slots; kernel refuses destructive changes to an
  open node. Storage serialized by the existing global scheduler lock; no async
  I/O or concurrent guest write stress yet. No Raspberry Pi execution test.
- Recovery assumes atomic sectors and honored flush; no claim of general
  EXT4 integrity on corrupt media or physical power loss.

## Build and host tests

```
make -f native/meta-qemu/Makefile all disk
make -f native/meta-qemu/Makefile host-test storage-test persist-test metadata-test
make -f native/meta-qemu/Makefile test
```

Build requires ARM64 GNU cross compiler or compatible LLVM tools (override
`CC_ARM`, `LD_ARM`, `OBJCOPY_ARM`), and e2fsprogs or libext2fs development headers.
Host tests include 80,000 scheduler dispatches and page allocations, 310
legacy transaction cuts, 2,522 new metadata cuts, 122 interrupted-recovery
cuts, malformed journal refusal, 96 create/delete reuse cycles and independent
libext2fs checks. Two persistence models assume sector atomicity. The extended
crash suite can take several minutes. QEMU and e2fsck were not available in the
build environment; the supplied automated guest tests still need execution.
