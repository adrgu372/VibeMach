# VibeMach Native 0.6 - Mach Lifecycle (QEMU virt only)

Independent continuation of v0.5, which passed the user's QEMU run.
No Pi, FAT32, old userspace or top-level Makefile changes; no XNU code imported.

## Linux

Download the raw ARM64 kernel Image, not a disk image. Run:

```
qemu-system-aarch64 -accel tcg,thread=multi -M virt,gic-version=2,secure=off,virtualization=off -cpu cortex-a53 -smp 4 -m 128M -nographic -monitor none -kernel VibeMach-Native-v0.6-QEMU.img
```

Or unzip in any repository/work directory:

```
make -f native/lifecycle-qemu/Makefile test
```

Requires AArch64 GCC cross tools, host C compiler, QEMU. LLVM alternative:

```
make -f native/lifecycle-qemu/Makefile test CC_ARM='clang --target=aarch64-none-elf' LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy
```

`host-test` runs host tests only, `all` builds the image, `run` starts QEMU,
`test` also checks the QEMU log (60-second timeout). Ctrl+A then X quits.
The guest powers off via PSCI after its test report.

## Scope and implementation

- Retains the original 20-thread, 19-task v0.5 regression phase, including
  SMP, preemption, migration, TLS/SIMD, IPC rights, synchronization and VM.
  The original expected VM counters remain unchanged. After the regression
  succeeds, four supervisor tasks are created and pinned one per CPU.
- 32 thread slots and 31 address-space slots total. Eight reusable child
  slots and eight reusable child process slots. All lifecycle operations
  serialized by the existing scheduler lock. One outstanding child or
  sibling per supervisor, child processes have a single thread. No nested
  child creation or orphan reparenting. Supervisors are test fixtures.
- `spawn` loads the embedded static ELF at runtime into a fresh address
  space. `thread_create` starts a sibling at a fixed ELF entry with separate
  zeroed stack and context. `wait`/`join` block until completion and consume
  the handle; completion status is 0..255, fault is reported as 128.
- Child handles include a 32-bit generation, owner and kind checks. Stale
  or foreign handles are rejected, and a slot cannot wrap its generation.
  PID/TID/ASID slots are recycled; raw IDs are not generation-safe handles.
- `fork` is restricted to single-threaded supervisor tasks, with eager
  copies of ELF backing and stack, saved register/SIMD/TLS context, and
  reference-counted COW for resident anonymous pages. Lazy mappings are
  inherited. No IPC rights inheritance or shared-object fork semantics.
- `exec` replaces the single-threaded child's image with the same embedded
  ELF in another entry mode, clears TLS/registers/stack and removes old VM
  arena mappings. No filesystem, arbitrary binaries or argv/envp yet.
- Exit clears stack mappings after switching to the kernel root. Final
  thread reaps anonymous frames; wait/join returns static slot backing to
  the reusable pool. ASID is broadcast-invalidated before reuse. Static
  ELF, stack and page-table memory is not returned to a physical allocator.
- Uses conservative local TLB flush on dispatch, broadcast ARM64
  VAAE1IS for live PTE changes and ASIDE1IS for ASID retirement/reuse.
  Not a software IPI acknowledgement protocol.

## Experimental ABI

x8 = syscall, svc #0, x0 return. Negative errno on failure. Existing ABI
0,2..8,10..13,20..22 unchanged except lifecycle exit status is masked to
8 bits. Dynamic operations are scoped to the test supervisor/child roles.

| x8 | Operation | Arguments/result |
|----|-----------|------------------|
| 30 | spawn embedded ELF | returns child handle |
| 31 | create sibling | returns thread handle |
| 32 | wait child | x0 handle, returns status |
| 33 | join sibling | x0 handle, returns status |
| 34 | fork | parent gets handle; child gets 0 |
| 35 | exec embedded ELF | on success does not return |

-3 invalid/foreign/stale handle, -11 capacity exhausted, -16 outstanding
child, -13 unauthorized role. No POSIX binary compatibility. No kill,
suspend/resume, arbitrary thread entry, dynamic IPC ports, file-backed
spawn, true general fork/exec, or orphan handling yet.

## Tests

First phase must pass original VM and SMP checks. Second phase four
supervisors each perform eight rounds of spawn+exec+wait, sibling+join,
fork+wait; each verifies stale handles, data/TLS/stack isolation and COW.
Each successful fork copies the parent's arena page on first child write.
Expected totals (not runtime observations):

```
[VM] PASS mandatory VM checks
[SMP] PASS v0.5 regression checks
[LIFE] four dynamic lifecycle supervisors started
...
[LIFE] spawn=32 fork=32 exec=32 join=32 wait=64 stale rejected=96 reused=...
[LIFE] demand=32 COW=32 live pages=0 reclaimed=68 CPU mask=0x000000000000000f
[LIFE] PASS mandatory lifecycle checks
[SMP] PASS all mandatory checks
```

Host tests cover scheduler/page-pool concurrency, queue invariants, rights,
refcounts and generation/owner/kind/exhaustion validation. They do NOT run
ARM64 guest lifecycle syscalls. Cross-build and host tests passed; QEMU not
installed in build environment, so actual guest execution must be verified.
1 MiB image limit enforced in Makefile. BSS RAM is accounted separately.
Do not flash to Raspberry Pi.
