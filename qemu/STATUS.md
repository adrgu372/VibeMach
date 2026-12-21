# Shared VibeMach roadmap preview

The QEMU `virt` build and the BCM2837 build share the native scheduler, VM,
IPC, VFS and InitRAMFS. Current guest verification covers the common
kernel, Pi emulated peripherals, VibeWindowServer, signed local
application updates and desktop preferences. See
[current validation](../docs/VALIDATION.md) and the [system roadmap](../docs/ROADMAP.md).

---

# Historical 0.16.0 experimental bulk candidate

Baseline v0.14.8: user reported full QEMU + Linux filesystem checks PASS.
New code spans parts of roadmap 0.15 through 0.18, not completed milestones.

- Native static CRT, argc/argv/envp, simple shell quoting, 16 args and 16
  environment strings up to 127 bytes each. SDK adds heap, realloc, integer
  formatting, getenv, native map-any and spawn. No dynamic linker or full POSIX.
- Canonical PTY modes, echo, erase/kill, EOF and CR/LF conversion; raw default
  preserved. No controlling terminals, sessions, job control or signal delivery.
- Shared resident anonymous frames between a parent and a suspended direct
  child, with max-permission enforcement. No general shared-memory namespace.
- Coarse irreversible operation-class capabilities inherited by children;
  not UID/GID, pathname sandbox, credentials, doas or complete security model.
- Nonblocking access to VirtIO RNG. No OS CSPRNG or TLS implementation yet.
- Native static IPv4 (10.0.2.15/24, gateway 10.0.2.2), Ethernet, ARP, ICMP echo,
  UDP, bounded queues and VirtIO Net. No TCP, DHCP, DNS, IPv6 or sockets POSIX ABI.
- QEMU VirtIO GPU 2D XRGB8888 640x480, fenced transfer/flush and input polling,
  exclusive display ownership, userspace software compositing and a child
  surface demo. No GPU 3D, Mesa, multi-client display protocol or actual Pi HAL.
- Host cross-compiler helper and example for VibeSDK. No VibePkg yet.

Validation here: three ARM64 boot images compiled, all host-test targets
passed (including runtime, PTY, UI, network), storage/persist/JBD2 310 crash
cuts passed, external SDK example built. QEMU, e2fsck and debugfs unavailable;
new guest integration and full guest regressions are pending. The unchanged
storage fixture images in prebuilt are inherited from validated v0.14.8;
old logs are historical, not claims of fresh QEMU runs. See logs/v0.16.0.

The 64-node VFS, 63-byte paths, 59-byte fast symlinks, fixed anonymous arena,
single child per parent and EXT4 profile limits remain. No last-link orphan
recovery. Static kernel image size excludes InitRAMFS and regression worker;
see prebuilt/v0.16.0/size-report.txt for measured memory reservations.

---

# 0.14.8 candidate — validation status

Baseline v0.14.7: user reported the full QEMU + Linux filesystem suite PASS.
Current build: new native POSIX-oriented subset, not a POSIX-complete OS.
Host tests: fast symlinks with 834 crash cuts (both persistence models),
independent libext2fs target bytes, link mode and free counts, 20,000 duplex
PTY cycles, SDK string/memory primitives, scheduler/VM/IPC and prior
storage regressions. ASan/UBSan on symlink and PTY host tests.
Cross-compiled all three ARM64 boot images; QEMU and e2fsck/debugfs tools
are unavailable in the authoring environment. `--posix` is a new real guest
regression with child PTY stdio, relative paths, SDK calls, reboot and Linux
filesystem verification, not yet executed.

Limits: symlink targets 1--59 bytes, path 63 bytes and 64 VFS nodes, existing
restricted EXT4 profile; no orphan chain or last-link unlink with open fds,
no long symlinks, no dynamic libc/argv/env, termios/job control or networking.
Core size measured in `prebuilt/v0.14.8/size-report.txt`.

---

# Status

## 0.14.7 — scalable group geometry, extent tree updates and hard links (candidate)

User confirmed `[ALL] PASS VibeMach 0.14.6 QEMU + Linux filesystem checks`.
The new code reads group descriptors on demand, handles multiple primary GDT
blocks and reserves all backup GDT blocks. A 128 KiB ownership bitmap audits
4 GiB windows at RW mount; subsequent serialized transactions use the audited
exclusive device and stage only needed descriptors and bitmaps. Volume geometry
is derived from 32-bit on-disk fields, not the former fixed group/volume arrays.
The full audit is deliberately conservative and will be slow on enormous volumes.

Mutable extent trees use path-local split, insertion, rekey, removal and root
collapse, with format depth checking through 5. Only one leaf-sized scratch array
is needed; the fixed 340-extents-per-file limit is gone. Streaming copy walks all
allocated runs. Large shrink can fall back to smaller valid committed truncations;
this fallback is not all-or-nothing on power loss. Very large last-link deletion
that exceeds the transaction workspace is still restricted pending orphan support.

Regular hard links share inode, link count, size and timestamps. Journaled link
and unlink preserve data until the last link is removed. An open descriptor on
an unlinked alias is redirected to a surviving name without changing its offset.
Last-link unlink with live descriptors remains explicitly refused (-EBUSY), and
symlinks remain open work. Namespace paths and node counts are still bounded.

Host: 900 sparse extents, depth-2 growth and collapse, deep copy, 1336 additional
power-cut simulations (716 for tree splits, 620 for link/unlink), independent
libext2fs validation of all bytes, shared inode and allocation counters. Tests on
129 groups with two GDT blocks and group 128 allocation passed on 1082130432-byte
and 4328521728-byte sparse volumes, including an interrupted GDT checkpoint and
interrupted replay. The 4 GiB-plus fixture also exercises a second audit window.
Tree/link and 1 GiB wide tests passed ASan/UBSan. Prior 9834 crash cuts and host
regressions passed. QEMU guest fixture now tests actual depth-2 writes and open
alias unlink, and the wide fixture tests the second GDT block after reboot.
All three ARM64 images cross-built. Kernel portion 125484 bytes, boot image
173612 bytes, static BSS 10333440 bytes. QEMU/e2fsck/debugfs unavailable here;
no 0.14.7 guest PASS claimed.

Still a restricted EXT4 format: 4 KiB blocks, 32-bit physical block numbers and
32-bit i_blocks sectors, no 64bit, huge_file, flex_bg, metadata checksums, journal
checksums/revoke, or general orphan handling. The theoretical 32-bit volume size
is nearly 16 TiB but was not tested at that scale. Full Linux EXT4 compatibility
is not claimed. Transaction and directory/namespace resource limits remain.

## 0.14.6 — streamed range writes and 64-bit file offsets (user-validated)

User confirmed `[ALL] PASS VibeMach 0.14.5 QEMU + Linux filesystem checks`.
The 256 KiB whole-file mutation cap is removed from descriptor writes,
truncate and large copy. VFS sizes and cursors and the EXT4 inode size fields
are 64-bit. The 4 KiB extent profile accepts logical sizes through
`0xffffffff * 4096` (16 TiB minus 4 KiB), including holes, with bounded
memory use. SEEK_SET/CUR/END use checked signed offsets; the legacy fixed
file and InitRAMFS keep their existing bounded semantics. A large write is
limited to 256 KiB per syscall/transaction, not per file. Atomic legacy
create/put still accept at most 256 KiB of input, and read calls remain
4 KiB. Large copy commits in chunks and visits allocated extents only;
a power loss can leave a valid partial destination. It is not atomic.

Range changes stage only affected blocks, bitmap counters, the inode and
its extent leaf. Sparse growth allocates no data; shrink releases whole
runs and zeros any retained partial tail. In-place overwrite preserves
neighbouring bytes. Full zero blocks become holes. Inode size high words
require the EXT4 large_file feature for files beyond 2 GiB. Unsupported
formats are still refused. The writable volume geometry is unchanged:
up to 128 MiB, eight groups, one GDT block, one external extent leaf (340
extents), no checksummed/64bit/flex_bg/revoke profiles. This is not a full
EXT4 filesystem or a claim that 16 TiB of physical data has been written.

Host: streamed 1.25 MiB, copy, overwrite across two blocks, truncate and
reextend, maximum-size sparse files, writes at >4 GiB and the last logical
block, high-offset copy, overflow refusal, external leaf accounting, 620
simulated crash cuts, complete block/inode reclamation. Same new suite
passed ASan/UBSan. Independent libext2fs read dense data, the high blocks
and holes of the 16 TiB-minus-4 KiB sparse inode and verified free counters.
Old host tests, 7500 metadata cuts, 310 JBD2 cuts, 1404 multigroup cuts and
both independent verifiers passed. All three ARM64 images cross-built.
Kernel portion 112980 bytes, boot image 160892 bytes, static BSS 10231472
bytes. QEMU/e2fsck/debugfs executables unavailable on the build host.
The focused guest fixture tests actual streamed writes and 64-bit seek,
stat, copy, truncate and remount; independent debugfs checks high physical
blocks without dumping the entire logical file. Run --file, then the full
prebuilt runner. No new guest PASS claimed.

## 0.14.5 — multi-group EXT4 candidate

User confirmed `[ALL] PASS VibeMach 0.14.4.1 QEMU + Linux filesystem checks`;
that version is the stable baseline. This candidate implements bounded
32-bit multi-group allocation (up to 8 groups, 32768 blocks, 8192 inodes,
4 KiB blocks, one primary GDT block, no flex_bg or checksums). Directory
placement balances group directory counts; regular files prefer the parent
inode group and fall back when space or inodes run out. Journaled changes
cover secondary bitmaps, inode tables, descriptor counters and the primary
superblock. Sparse-super backup blocks are reserved and never replay targets.
The legacy single-group root-only transaction test helper remains restricted
to one group. Transaction workspace grows to 96 afterimages; 256 KiB mutation
limit and single external extent leaf remain unchanged.

LLVM ARM64 cross-build of all three images and host regressions passed.
The two-group fixture fills group 1 through actual journaled creates,
then places data blocks in both groups, verifies rename and full reclamation.
1218 commit interruptions and 186 interrupted replays passed in two persistence
models. The original 7500 metadata cuts and 310 legacy JBD2 cuts also passed.
Independent libext2fs verifies file data, physical mapping, per-group free
block/inode and directory counters and cleanup. Two groups tested; the
8-group upper bound is not a claim of full topology validation.

QEMU and e2fsck/debugfs executables are unavailable on this build host.
Run `bash native/services-qemu/run-prebuilt.sh --multi` then the complete
runner. Full guest suite now includes multi-group allocation, cross-group
reuse and guest/Linux recovery of a committed secondary-group transaction.
The candidate remains restricted to disposable disk images.

## 0.14.4.1 — native VM syscall dispatch hotfix

The user reported failure in the first `--file` guest boot after the
main QEMU suite. Inspection found that syscall 20 (map_anon), 21 (unmap)
and 22 (protect) were implemented only in the phase 0/1 regression
dispatcher. Phase 2 applications got -38 (ENOSYS); the new 256 KiB
file fixture would exit at step 11 when mapping its input buffer. The
provided log tail does not include that child exit status.

The fix routes these operations before the phase branch under the same
scheduler lock and kernel page tables. The ABI is unchanged; operations
remain restricted to the current process's 64-page anonymous arena.
The focused fixture now tests range errors, duplicate mappings,
read-only protection, actual mapped data, unmapped copy rejection and
repeated unmap, without removing any prior storage assertion.

All three ARM64 boot images were rebuilt with Clang/LLD. The host suite,
storage and fixed-file persistence tests passed; libext2fs independently
rechecked the unchanged dense/sparse 256 KiB filesystem fixtures.
Measured kernel portion: 103,228 bytes; boot image: 151,148 bytes.
The filesystem sources and crash fixtures are unchanged from 0.14.4.
QEMU and e2fsck/debugfs were unavailable here. Run
`bash native/services-qemu/run-prebuilt.sh --file` first, then the same
command without arguments for full validation. The user subsequently reported the full QEMU and Linux filesystem PASS.

## 0.14.4 — host-validated candidate; guest validation pending

Built from the supplied v0.14.3 source snapshot. The writable one-group EXT4
profile now supports file mutations through 256 KiB and up to 80 staged blocks
per journal transaction. The on-disk extent format supports four inline extents
or a single external leaf, journaled with its owning inode and block bitmap.
The external extent block is included in i_blocks and released during replace
and unlink. The allocator still audits ownership and allocation counters before
writes; aliases, malformed leaves and unsupported deeper trees are rejected.

Host results: all existing scheduler, VM, IPC, cache, DMA, VFS, FDT, futex,
slab, port and VC4 packet tests passed. The storage and persist suites passed.
The journal create suite passed 310 simulated crash cuts; the metadata suite
passed 7,500 cuts, including 122 interrupted recovery cuts. Independent
libext2fs verified byte-for-byte dense and sparse 256 KiB files, the 264-sector
sparse inode (32 data blocks + one extent leaf), allocation counters and full
reclamation of allocated data, extent blocks and inodes.

ARM64 cross-compiled with Clang/LLD (GNU cross-tools unavailable in this build
environment): 151,276-byte boot image; 103,356-byte kernel portion; 37,920-byte
InitRAMFS; 10,000-byte embedded regression worker; 10,130,496-byte static BSS.
The new guest fixture and all three boot images compile. Neither QEMU nor the
e2fsck/debugfs executables were available here; the v0.14.4 guest matrix and
external fsck have not been run. The older v0.14.3 results below are historical.
Run `bash native/services-qemu/run-prebuilt.sh` on Linux to validate the
shipped images, or `make TARGET=qemu test-all` to rebuild and validate.

Still restricted: 16 MiB private one-group write profile, 256 KiB mutation
limit, one external leaf per regular file, single-block directories, no
checksummed journals, revoke records, hard links or symlinks. No changes to
physical Pi support. Next: multigroup allocation and audit/recovery, larger
streamed mutations and general POSIX userspace. Do not mount real user data
with this experimental writable profile.

The 1 MiB target applies to the kernel core. `CORE_BUDGET_BYTES` is configurable;
`BOOT_BUDGET_BYTES` is an optional additional gate. Both accept zero to disable.

## 0.14.3

Zero-filled logical blocks are represented as sparse holes. Writes and
truncation preserve file length and update physical sector counts. The
QEMU fixture verifies a 64 KiB file that contains one allocated block, and
debugfs confirms eight 512-byte sectors after reboot.

The filesystem worker supports mount, unmount and remount between
read-only and read-write profiles. Unmount refuses live disk descriptors.
A write failure fences the device against further writes in the same boot.
A new read-only mount after unmount still validates the clean on-disk
format before exposing files. Commands can reach the console even if
the disk transaction path has failed.

## 0.14.2

Regular files in the writable EXT4 profile support descriptor-based
overwrite and append through journaled transactions. Existing descriptors
survive rename and can observe truncation, including an offset that is now
past EOF. Unlink with an open descriptor is still rejected.

The stat and fstat ABI exposes the inode, size, mode, owner/group IDs,
link count and inode timestamps. Creation and data replacement stamp
the inode from the RTC. The descriptor tests verify append, rename,
truncate, stat, fsync and fdatasync, then reboot and independently check
the bytes with debugfs and filesystem integrity with e2fsck.

## 0.14.1

The restricted writable EXT4 profile supports file mutations through
64 KiB. It records contiguous allocations as inline extents, batches
larger transactions, and rotates the journal write cursor, wrapping
between transactions. Recovery verifies a transaction at any valid
contiguous position in the journal. Only one transaction remains active.

The host suite checked 3,466 crash cuts, including 822 cuts for the
64 KiB create at a noninitial journal position. QEMU verified 64 KiB
copy and truncate across reboot, with the file contents checked by
debugfs and filesystem integrity verified by e2fsck. The 12-case CPU/RAM
matrix also passed.

The GNU boot image is 104,496 bytes, with a 66,776-byte kernel portion,
27,656 bytes of InitRAMFS, and a 10,064-byte embedded regression worker.
The statically cleared BSS span is 9,732,048 bytes. The fixed boot
reservation is 9,836,544 bytes. No general heap exists.

Write support still uses a one-group profile, up to four inline extents
per file and a single contiguous journal transaction. Revoke,
checksummed journals, and allocation into deep extent trees remain open.

## 0.13.5

Mach ports use generation-tagged names local to each process. RECEIVE
ownership controls destruction and exceptions, and SEND rights can be
copied between a parent and its direct child. Destroyed ports invalidate
SEND aliases and keep a consumable dead-name event in the recipient's
namespace. Process cleanup retires its names and destroys its RECEIVE ports.

A parent can register an exception port for a direct child and receive a
typed trap event with the child handle, ESR, PC and valid fault address.
The QEMU process fixture verifies actual EL0 exception delivery and default
SIGSEGV collection. A full or stale exception port does not delay a faulted
task's cleanup. The guest also verifies delegated SEND rights and dead
names across independent process namespaces.

## 0.13.4

Private futexes wait on resident, aligned userspace words using address
space scoped keys. The compare and queue insertion share the scheduler
lock with FIFO wakeup, timeout and cancellation. The scheduler now applies
priority inheritance to the existing task mutex, chooses the highest
priority waiter for handoff, and clears the boost on unlock or owner exit.
The single-mutex profile rejects a recursive lock.

The full topology matrix verifies the futex wait, wake and timeout paths
and an actual priority boost in the contended mutex regression. Shared
cross-process futex keys, a general mutex graph, and Mach exception ports
are outside this milestone.

## 0.13.3

Init adopts orphaned child processes and the kernel reaps adopted
zombies after their descriptor cleanup. Init shutdown drains remaining
descendants through the same cancellation path. The QEMU process fixture
covers a parent exiting while its child is blocked on a pipe.

Child exits set a coalesced SIGCHLD event. A parent can poll it or sleep
until notification or timeout. This is the native child-notification ABI,
with no userspace signal-handler installation yet.

A slab zone backed by usable physical pages stores software-timer
objects. Empty slabs return to the physical allocator. Sleep, expiry
and task-exit paths clean up timer objects, with a guest leak check at
shutdown and a host test for alignment, exhaustion and reuse.

## 0.13.2

The normal guest boot tests clock syscalls, nanosleep, and child process
controls. Monotonic time uses the ARM counter. Realtime reads the
discovered PL031 RTC at whole-second precision, and the QEMU runner
checks it against a known virtual-clock date. Software sleep deadlines
round up to hardware ticks and can shorten the next idle interval.

A parent can suspend or resume an owned child by its generation-tagged
handle. A suspended task cannot be dispatched even if its IPC or I/O
completes. SIGINT, SIGTERM and SIGKILL use default termination, and a
faulted child is reported as SIGSEGV when collected. The ABI does not yet
install signal handlers or deliver SIGCHLD. Pending work includes
reparenting, general thread controls, priority inheritance, futexes,
and further Mach port semantics.

## 0.13.1

The physical frame allocator now sizes its reference table from detected
RAM and reserves the kernel, DTB, declared Device Tree reservations and
allocator metadata. Anonymous pages and COW use the resulting frame pool.
The 128 MiB guest detects 32,768 frames and reserves 2,771. The 512 MiB
guest detects 131,072 frames and reserves 2,819. Host tests exercise frame
IDs above 65,535 and verify reuse and permanent reservations.

The GNU boot image is 97,440 bytes, including 26,672 bytes of InitRAMFS
and 9,952 bytes of regression worker ELF. The kernel portion is 60,816
bytes. The statically cleared BSS span is 9,612,128 bytes, and the static
boot reservation is 9,709,568 bytes. Runtime frame metadata adds 65,536
bytes at 128 MiB or 262,144 bytes at 512 MiB. No general kernel heap exists.

## 0.12.2

VibeKit allocates DMA spans from a dedicated 64 KiB reservation. Block
and RNG queues share the VirtIO MMIO transport and validate the memory
they hand to devices. QEMU supplies entropy through a standalone driver.
The boot probe reads two DMA responses and checks forward progress. This
driver is an entropy source for later kernel use and currently has no
userspace interface.

Supported devices currently use boot-time discovery and orderly shutdown.
Runtime bus hotplug and suspend/resume remain pending. The QEMU VirtIO
transport used here exposes fixed MMIO endpoints.

## 0.12.1

QEMU passes its Device Tree to a bounded FDT parser. The Platform Expert
discovers RAM, PL011 and VirtIO MMIO. The VibeKit registry matches and
attaches the existing console and block drivers using the discovered MMIO
and IRQ resources. The registry tracks references and checks overlap.
The host checks include malformed FDT inputs, 3,200 mutations and
ASan/UBSan. The guest verified the detected RAM across the full boot matrix.

The GNU boot image is 93,312 bytes, including 26,672 bytes of InitRAMFS
and 9,952 bytes of regression worker ELF. The kernel portion is 56,688
bytes. The statically cleared BSS span is 9,932,160 bytes. No general
kernel heap exists, and the total static boot reservation is 10,025,472 bytes.

## 0.11.3

PSCI discovery and the scheduler handle one, two or four QEMU Cortex-A53
cores. The guest regression passed twice per topology at both 128 and
512 MiB, for twelve independent boots. `make test-matrix` repeats the
matrix and saves one log per boot.

## 0.11.2

The QEMU block transport supports eight outstanding requests. Its
generation-tagged BIOs use device-owned bounce buffers. Invalid DMA ranges
and out-of-range sectors are rejected. Timeout fences the device while
reserving its DMA memory, and flush waits for earlier requests.

The filesystem worker consumes a bounded FIFO of suspended EL0 callers.
It parks CPU 0 on IRQ or timer with the scheduler lock released during
storage waits. Other cores can continue scheduling. A parent can request
termination of a direct child with no outstanding children (syscall 67
takes its generation-tagged handle). A queued I/O call can be discarded,
and an active transaction finishes before the kernel frees the
caller's address space or descriptors.

The block cache supports pinned reads, dirty staging, controlled eviction,
and barrier writeback. Its fixed-file API preserves synchronous durability.
JBD2 journal and checkpoint sectors use write-through with the existing
durable barriers. Failed writes fence later writes.

QEMU scratch tests check concurrent read/write, queue saturation, real
backend EIO, retirement after abandonment, timeout, and timer preemption
on other cores during a blocked request. The process test cancels an EL0
child with a BIO in flight, checks exit and handle lifetime, and verifies
the filesystem byte-for-byte before an independent e2fsck. The full
existing VM, IPC, lifecycle, persistence and JBD2 regressions remain active.

The Pi port has no bootable target yet. VC4 builds for Cortex-A53 and its
packet builders have host tests. The QEMU build does not link the Pi driver.
Bluetooth, Pi firmware, display integration, and physical GPU testing
remain pending. The imported Wi-Fi and USB source files need VibeMach
platform and subsystem adapters before they can be built into a kernel.

The current GNU build's kernel, InitRAMFS, BSS and memory reservations
are recorded in `build/services-qemu/size-report.txt` and the QEMU release.
The separate VC4 object reserves 1,359,872 bytes of BSS for offscreen and
DMA buffers.

Run `make TARGET=qemu test` for Native regression and `make check-pi-v3d`
for the Pi driver checks. `make release` runs both and packages the QEMU
image, regression log and size report under `build/services-qemu/`.
