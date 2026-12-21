# 0.16.6-browser-kernel (experimental 0.5.4 source checkpoint)

- Process pending signals distinct from per-pthread pending signals; process
  job-control/kill and thread-directed SIGPIPE; guest conformance pending.
- Process umask, journaled regular-file mode/ownership, chmod, and local
  socket peer credentials; single-user compatibility profile, not a sandbox.
- QEMU slot masks widened to 64 bits, 16 process slots, 31 secondary pthread
  slots and 192 MiB anonymous VA. The Pi resource profile keeps old bounds.
- New host and guest acceptance probes; host tests pass, ARM64 build/boot
  not executed. See browser-port/CONTINUARE.md in distribution root.

# 0.16.0 (experimental bulk candidate)

- Native initial stack, CRT, shell argument parsing, environment, heap and
  integer formatting in VibeSDK; independent SDK app build helper.
- Native canonical PTY discipline, scoped parent/child shared pages and
  irreversible operation-class capability restrictions.
- VirtIO Net with Ethernet/ARP/IPv4/ICMP/UDP and user-accessible VirtIO RNG.
- VirtIO GPU 2D, VirtIO keyboard/mouse, bounded display/input APIs and software
  userspace compositor with a shared child surface.
- Unified guest runner includes new real UDP echo and GPU/input smoke test;
  old regression checks retained. Three ARM64 builds and host tests passed;
  QEMU/independent e2fsck pending. This is not a completed 0.15--0.18 roadmap.

## 0.14.8

- User validated the full v0.14.7 QEMU/e2fsck suite.
- Journaled EXT4 fast symlink create/rename/unlink, mount/audit validation,
  `readlink` and `lstat`. Relative and absolute targets, dangling/cyclic
  links, physical per-process cwd and inherited cwd, `cd` and `pwd`.
- Initial public freestanding VibeSDK (`libvibe.a`, ABI v1) with checked
  filesystem/PTY calls, process-local errno and C memory/string primitives.
- Raw PTY master/slave, duplex bounded queues, blocking scheduler waits,
  stdin/stdout/stderr attachment on spawn, reference-counted cleanup,
  `isatty` and shared window size.
- New guest fixture and reboot test; host crash-model and independent
  libext2fs checks, 20,000 duplex FIFO cycles. Guest tests pending.
- Still restricted: fast symlinks only, bounded namespace/path lengths,
  last-link unlink with live fds, no complete libc or controlling-terminal
  job control.

# Changelog

## 0.14.7

- Remove fixed group/volume arrays; audit fixed-size ownership windows, read GDT
  descriptors on demand and journal changes across multiple GDT blocks.
- Mutate extent trees along bounded paths with journaled splits, rekeying,
  removal and collapse; copy/resize operate across multiple leaves.
- Add VM_SYS_LINK, shell ln, shared inode aliases and open alias unlink with a
  surviving name. Retain the last-link live-descriptor refusal.
- Add 900-extent depth-2, hard-link, 129-group and second audit-window tests,
  1336 new power cuts, independent libext2fs verification and QEMU fixtures.
- Host/LLVM/ASan/UBSan pass; QEMU/e2fsck validation pending.

## 0.14.6

- Use 64-bit EXT4 inode sizes, VFS positions and checked seek operations.
- Introduce journaled range writes and sparse resize; remove the 256 KiB
  per-file limit while retaining bounded transactions and legacy atomic
  create/put. Copy large sparse files by allocated extents, not logical size.
- Host-validate 1.25 MiB dense and 16 TiB-minus-4 KiB sparse files, 620 crash
  cuts, ASan/UBSan and independent libext2fs reads and counters.
- Extend the existing QEMU descriptor fixture and external disk checks.
  v0.14.5 and v0.14.6 were confirmed by the user.

## 0.14.5

- Journal block and inode allocation across bounded EXT4 groups.
- Validate all group metadata, ownership, counters and backup reservations.
- Prefer directory balancing and local file placement; fall back on exhaustion.
- Recover secondary-group mutations; refuse journal targets in backup metadata.
- Preserve single-group regressions and add two-group fill, crash and replay
  fixtures, independent library checks and focused `--multi` guest tests.
- Host and LLVM builds pass; QEMU/e2fsck validation pending.

## 0.14.4.1

- Route native anonymous map, unmap and protect syscalls through the shared
  EL0 dispatcher before selecting the regression or userspace phase. In
  0.14.4 the normal userspace dispatcher returned ENOSYS for these calls.
- Preserve the original storage tests; extend the file fixture with mapping
  boundary, duplicate map, read-only copyout and unmap checks.
- Report the exact fixture step and missing guest markers; reject nonzero
  shell child exit statuses. Add a focused prebuilt `--file` runner.
- LLVM cross-build and host tests passed; QEMU/e2fsck validation pending.
  No changes to the EXT4 or journal implementation.

## 0.14.4

- Increase bounded journaled regular-file mutations to 256 KiB.
- Add standard single-external-leaf EXT4 extent trees, with allocation,
  ownership auditing, sparse reads and transactionally reclaimed tree blocks.
- Preserve the 64 KiB regression and extend exhaustive crash injection to
  dense 256 KiB files and 32 sparse extents.
- Add a guest fixture for the 256 KiB boundary, demand-paged input, descriptor
  access, extent accounting and remount. Independent libext2fs checks pass;
  QEMU and e2fsck execution are pending on a host with those tools.
- Use freestanding ELF64 wire declarations; build ARM64 with GNU or LLVM.
- Apply the configurable 1 MiB budget to the kernel core, not the complete
  boot image. Optional boot-image budget defaults to disabled.

## 0.14.3

- Represent zero-filled extents as actual sparse holes, with persisted inode
  sector counts checked independently after QEMU reboot.
- Add dynamic mount, unmount and read-only remount with an open-file check
  and a write fence that survives remount.

## 0.14.2

- Add journaled descriptor writes and append to writable regular files.
- Keep open descriptors valid across rename and truncation.
- Report inode mode, UID, GID, links and timestamps through stat and fstat.
  Stamp file creation and replacement and add fdatasync.

## 0.14.1

- Increase bounded EXT4 mutations from 16 to 64 KiB and coalesce physical
  allocations into inline extents.
- Rotate and wrap the JBD2 journal between transactions, with recovery
  from noninitial descriptor positions.
- Verify 64 KiB data and metadata in QEMU and independently with
  debugfs, e2fsck and exhaustive crash cuts for the tested operation.

## 0.13.5

- Give each task a local port namespace with generation checks and separate
  SEND/RECEIVE rights, and deliver dead-name events after destruction.
- Add parent-child SEND delegation and optional exception ports that
  report EL0 traps to a parent's receive port.

## 0.13.4

- Add address-space-private futex waits, FIFO wakeups, timeouts and
  cancellation.
- Apply priority inheritance to the existing task mutex and hand off to
  the highest-priority waiter.

## 0.13.3

- Reparent orphaned processes to init, reap adopted zombies and drain
  remaining descendants at shutdown.
- Add a coalesced native SIGCHLD event and a deadline for waiting on it.
- Store software timers in a reclaimable slab zone backed by the physical
  allocator.

## 0.13.2

- Add monotonic clock reads, PL031 realtime and nanosleep.
- Add parent-scoped suspend, resume and default termination signals with
  QEMU tests for suspended pipe producers and signal exit statuses.

## 0.13.1

- Size the physical page pool from QEMU Device Tree RAM and exclude
  kernel, DTB, firmware reservations and the reference table itself.
- Exercise reservations, 32-bit frame handles, reuse, and both QEMU
  memory profiles.

## 0.12.2

- Add a bounded VibeKit DMA allocator with contiguous spans, alignment,
  address translation and generation-checked release.
- Share modern VirtIO MMIO setup between the block and entropy drivers.
  Both use allocated DMA buffers. QEMU verifies actual entropy
  completions from the host-backed VirtIO RNG device.

## 0.12.1

- Parse the boot Device Tree and discover QEMU RAM and device resources.
- Register, match and attach PL011 and VirtIO Block in VibeKit, with
  reference tracking, shutdown and resource overlap checks.
- Verify malformed FDT inputs under ASan/UBSan and match detected RAM
  against all QEMU test configurations.

## 0.11.3

- Detect available QEMU CPUs with PSCI and keep affinities and run queues
  within the discovered set. Verify two boots each at 1, 2 and 4 CPUs
  with 128 and 512 MiB.
- Add a repeatable matrix target and include its logs with each release.

## 0.11.2

- Deferred filesystem syscalls through a bounded scheduler wait queue and
  parked the filesystem worker on IRQ with the scheduler lock released.
- Added pinned block buffers, writeback and dirty-buffer fencing while
  preserving the EXT4/JBD2 commit ordering and fixed-file durability.
- Added generation-scoped cancellation of a direct child without descendants.
  Active DMA and filesystem transactions retire before process cleanup.
- Added QEMU cases for concurrent writes, injected device errors, timeout,
  timer preemption under I/O, and child termination during a DMA request.

## 0.11.1

- Added bounded BIO submission and completion, generation-tagged handles,
  queue backpressure, DMA bounce buffers, flush ordering and VirtIO MMIO IRQ
  completion. Kept the serialized EXT4/JBD2 compatibility path.
- Added a four-core QEMU transport test and corrected unattended e2fsck journal
  replay on disposable copies.
- Replaced inherited VibeOS ABI declarations and created a Native-only checkout.
- Added kernel size enforcement and reporting, QEMU build/test targets and
  release packaging.
- Adapted the approved VC4 driver to a platform interface for MMIO, DMA, QPU
  enable, timing and logging, with atomic ownership of shared GPU buffers.
  Imported only the CYW43, Arasan SDIO and USB/HID sources from the approved ZIP.
