# VibeMach Native v0.8 - Storage Core (QEMU virt, AArch64)

Independent extension of the v0.7 QEMU experiment. The Pi kernel and the
previous versions are unchanged. No FAT32 or Linux kernel code is included.
All previous mandatory SMP, VM and lifecycle guest checks are retained;
PID 1 then checks VFS and, if mounted, the supplied EXT4 test fixture.

## Run (Linux)

From the repository root after extracting this archive:

```
qemu-system-aarch64 -accel tcg,thread=multi \
  -M virt,gic-version=2,secure=off,virtualization=off \
  -cpu cortex-a53 -smp 4 -m 128M -nographic -monitor none \
  -global virtio-mmio.force-legacy=false \
  -drive file=native/storage-qemu/prebuilt/disk.ext4,format=raw,if=none,id=vd0,readonly=on \
  -device virtio-blk-device,drive=vd0 \
  -kernel native/storage-qemu/prebuilt/kernel.img
```

Expected new checks: `[STORAGE] VirtIO Block online`, `[EXT4] mounted /disk
read-only`, `[EXT4] PASS disk read, seek, readonly, ELF spawn`, then `vm>`.

```
mount
lsblk
df
ls /
ls /disk
ls /disk/bin
cat /disk/hello.txt
run /disk/bin/hello
exit
```

Exit returns to init and shuts down QEMU. Ctrl+A then X force-quits.
No physical disk or SD card is needed. The test disk is 16 MiB, separately
attached and also protected against writes by QEMU. A boot without a disk
falls back to InitRAMFS and skips the EXT4 fixture checks.

## Build and test

Requires cross GCC/binutils (or Clang/LLD/llvm-objcopy), host C compiler,
Python 3, e2fsprogs and QEMU for the guest test. On Debian/Ubuntu:
`sudo apt install gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu qemu-system-arm python3 e2fsprogs`.
The fixture generator also has a fallback using libext2fs-dev if mke2fs is
unavailable; this is a host-only tool and is not linked into the guest.

```
make -f native/storage-qemu/Makefile all
make -f native/storage-qemu/Makefile host-test storage-test
make -f native/storage-qemu/Makefile test
make -f native/storage-qemu/Makefile run
```

Clang alternative: append `CC_ARM='clang --target=aarch64-none-elf'
LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy` to make invocations. `test` runs
host tests and the prompt-driven QEMU integration test. The Makefile
checks that the kernel image (including embedded InitRAMFS) is <= 1 MiB.
Outputs are in `build/storage-qemu/`. The prebuilt disk was generated via
libext2fs because the mke2fs executable is absent in the build environment.
`e2fsck -fn disk.ext4` is a recommended additional read-only check on Linux;
full e2fsck validation and guest QEMU execution were not possible here.

## New architecture / constraints

- VirtIO MMIO modern transport, split virtqueue, one synchronous read at
  a time, 512-byte sectors; bounded timeout, no guest block-write path.
  QEMU virt address map and coherent RAM assumed; no PCI, IRQ-driven I/O,
  hotplug, DMA cache maintenance for physical boards, or legacy transport.
- Generic block device + 16-sector direct-mapped cache. All current VFS
  requests and cache access are serialized by the existing scheduler lock.
  This is safe from concurrent use in this kernel, but synchronous disk
  waits block other scheduler operations. Asynchronous queues are future work.
- RAW, first primary Linux MBR partition or first Linux filesystem GPT entry;
  GPT primary header and entry-array CRC checked (up to 128 entries, 128 bytes
  each). No extended MBR, backup-GPT recovery or arbitrary mount command.
- EXT4 profile: clean revision 1 filesystem, 1/2/4 KiB blocks, 32-bit block
  numbers/group descriptors, extents (tree depth <=3), filetype, optional
  clean journal, sparse_super and large_file. Reads sparse/unwritten extents
  as zero. Rejects recovery-required, metadata checksums, 64bit, flex_bg,
  indexed directories, encryption, inline data, unsupported feature bits.
  Directory entries, inode bitmap, sizes, extent bounds and GPT CRC are
  checked; this is NOT a complete e2fsck or data-integrity verifier.
- Boot-time mount of one EXT4 volume at /disk, with bounded directory
  discovery into the existing VFS namespace. File contents read on demand;
  no whole-file mount preload. Fixed 64 VFS nodes total, 63-byte absolute
  paths, directories <=64 KiB, regular files <=16 MiB, ELF <=256 KiB.
  Regular files/directories only. No symlink semantics, no Unix permissions
  beyond read-only filesystem policy. Unsupported names/types refuse mount.
  Mount is atomic in the namespace; errors leave the InitRAMFS available.
- The supplied init tests expect `/disk/hello.txt` and `/disk/bin/hello` on
  mounted disks. Use the supplied fixture to run the test image.
- Existing userspace syscalls retained; syscall 49 queries disk statistics
  (0 mounted, 1 sectors, 2 fs block size, 3 fs blocks, 4 cache hits, 5 misses,
  6 partition type 0 raw/1 MBR/2 GPT, 7 free blocks). `mount` lists mounts,
  `df` displays total/free bytes and cache counters; `lsblk` displays disk.
  Fixed the shell printing exit status before its child had finished.
- No write path, journal replay, fsync, SDHOST or hardware verification yet.

## Verification

ARM64 cross-compiled; host VFS, scheduler/VM/lifecycle regression suite
passed (80,000 dispatches, 80,000 allocations). Host storage test on a real
libext2fs-created image passed RAW/MBR/GPT, cross-block file reads, ELF load
validation, cache, read-only policy, malformed extent/directory, bad GPT
CRC, unsupported flags, dirty journal and truncated disk rejection. Storage
suite also passed ASan/UBSan. QEMU is not installed here: guest execution,
actual VirtIO traffic and runtime regression checks remain unverified.

Format references (independent implementation): Linux EXT4 on-disk format
https://www.kernel.org/doc/html/latest/filesystems/ext4/index.html and OASIS
VirtIO specification https://docs.oasis-open.org/virtio/virtio/v1.2/virtio-v1.2.html.
