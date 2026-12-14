# VibeMach Native v0.9 - Persistent Storage, stage A (QEMU only)

Based on the user-validated v0.8. No changes to the Raspberry Pi kernel or FAT32.
This is intentionally NOT general EXT4 read-write and does not implement JBD2.
Use only a disposable private copy of the bundled 16 MiB image, not a physical disk
or production filesystem. It contains a single preallocated writable file,
`/disk/persist.txt` (64 bytes). All other files and directories remain read-only.

## Run the prebuilt image on Linux

Extract the archive into a repository or an empty directory. From its root:

```sh
cp native/persist-qemu/prebuilt/disk.ext4 test.ext4
qemu-system-aarch64 -accel tcg,thread=multi \
  -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 \
  -smp 4 -m 128M -nographic -monitor none \
  -global virtio-mmio.force-legacy=false \
  -drive file=test.ext4,format=raw,if=none,id=vd0,cache=writeback \
  -device virtio-blk-device,drive=vd0 \
  -kernel native/persist-qemu/prebuilt/kernel.img
```

At `vm>` run:

```
mount
cat /disk/persist.txt
write /disk/persist.txt VibeMach persistent test OK
sync
cat /disk/persist.txt
write /disk/hello.txt forbidden
exit
```

The second write must return `error -30` (EROFS). `write` overwrites from offset
zero, does not truncate, and cannot grow a file. The 27-byte sample replaces the
original 27-byte prefix, leaving the trailing spaces and newline. The guest
selftest rewrites identical bytes (not a reset of existing content). Boot again
with the SAME `test.ext4`, without copying the pristine image over it, and read
`/disk/persist.txt` to verify persistence. After shutdown, run `e2fsck -fn test.ext4`.
Do not mount the image on the host while the guest owns it.

## What changed

- VirtIO modern MMIO request types IN, OUT, FLUSH; no writable mode unless device
  advertises FLUSH and is not read-only. Bounded timeout, status/used-ring checks.
- Sector read-modify-write with write-through, invalidate cache before writes,
  explicit flush before successful return, fail-stop writes after I/O errors.
- `sync` and `fsync` syscall wrappers (experimental ABI 50 and 51), shutdown flush.
- Fixed-file overwrite gate: clean one-group 4KiB EXT4 profile, exact 64-byte file,
  one inline written extent, inode and block bitmap checks, metadata exclusion,
  scan allocated inode inline extents for aliasing including journal inode.
  Unsupported profiles stay read-only; this is not a full consistency checker.
- `write PATH TEXT` and `sync` shell commands; `mount` reports limited RW mode.
- No allocator, inode changes, timestamps, truncate, create, unlink, rename,
  directory modifications, journal transactions, crash recovery or async I/O.
  A torn data-sector write remains possible. FLUSH cannot prevent hardware faults.
  The existing global scheduler lock still serializes I/O and can delay CPUs.

## Build and tests

From repository root, GNU AArch64 cross tools (or override CC_ARM, LD_ARM,
OBJCOPY_ARM), Python 3, host C compiler, mke2fs/e2fsck (or libext2fs-dev fixture
fallback):

```sh
make -f native/persist-qemu/Makefile all host-test storage-test persist-test
make -f native/persist-qemu/Makefile test
make -f native/persist-qemu/Makefile run
```

`test` creates a disposable copy of the disk, runs 2 RW boots and 1 RO boot,
compares entire disk images against the exact intended byte change, and invokes
`e2fsck -fn` if installed. `run` preserves a separate `run-disk.ext4` across runs.

Host tests performed: 80k dispatches, 80k page allocations, VFS bounds, EXT4 RO
regression, persistence remount, full image comparison, bounds, alias/metadata
refusal, injected write/flush errors, ASan/UBSan persistence test. Independent
libext2fs read of the written file and allocation bitmaps also passed. QEMU and
e2fsck were unavailable in the build environment; execution and a complete fsck
have NOT been validated. The kernel image is 78,548 bytes including initramfs.
