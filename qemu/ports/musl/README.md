# VibeMach musl static port preview (ARM64)

Status: experimental, NOT a completed libc port. No Linux kernel is included.
Pinned input: kraj/musl v1.2.5, commit 0784374d561435f7c787a555aeab8ede699ed298.
The offline archive contains five unchanged upstream functions in upstream-subset,
verified by Git blob hashes. The accompanying minimal declarations and probe
are VibeMach code. The upstream MIT permission notice is preserved in COPYRIGHT;
the full checkout contains the complete upstream notices. Native additions use
GPL-3.0-only. The full library is not vendored or precompiled in this archive.

## Design

* Linux AArch64 syscall identifiers are translated in userspace by bridge.c.
  The kernel continues to use its original native ABI. Unimplemented operations
  fail with ENOSYS or another explicit error. No Linux binary compatibility is promised.
* ELF64 fixed-address ET_EXEC loading, mapped program headers, static PT_TLS
  template validation, and custom start.S/start.c auxiliary-vector startup.
* Initial-thread TLS uses musl startup, native TPIDR_EL0 context preservation,
  and actual entropy. Thread creation disabled; direct unadapted SVC paths trap.
* Kernel adds prefault for user buffers, anonymous PROT_NONE reservations,
  filesystem-worker open/create/truncate, and typed directory enumeration.
* Full musl cross-build is attempted with build-musl.sh (host Linux/network and
  GNU cross compiler required). It fetches and verifies the exact pinned commit,
  saves the patch and license, builds static libc, links the smoke app and makes
  a separate kernel. It is an unvalidated build recipe, not a confirmed build.

## Limits

No dynamic loader, Linux executables, full POSIX, fork/exec, pthread creation,
POSIX sockets, signals, full ioctl/fcntl, credential enforcement, or file-backed
mmap. No fixed or executable anonymous mappings. Vectored I/O uses multiple
native operations and is not atomic; read/write may return short 4 KiB results.
File modes are fixed; rename refuses overwrite; directory enumeration does not
synthesize dot entries; path length <64 bytes. Memory limits: 256 KiB static
user image, 256 KiB anonymous arena, 16 KiB stack, 12 descriptors per process,
16 arguments/environment entries. These must grow before porting TCC or Make.
Native entropy is required for full musl startup. No invented random fallback.
The full library's public headers are not a guarantee of implemented calls.

## Tests

Actual results: musl subset source hashes verified, Clang/LLD ARM64 cross-build,
ASan/UBSan adapter tests with mock syscalls, all original and new ELF validation,
malformed TLS/interpreter rejection, VFS regression, host scheduler/page tests.
See top-level musl-local-tests.log. The full musl build and QEMU guest execution
were not possible in the packaging environment (network download and QEMU absent).
