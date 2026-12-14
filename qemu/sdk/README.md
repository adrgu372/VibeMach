# VibeSDK native ABI v1 (initial, ARM64)

The public userspace library is a small freestanding static `libvibe.a`.
It is not a full POSIX libc and does not provide Linux binary compatibility.
The prefixed calls expose native filesystem, process and PTY operations with
POSIX-style error returns (`-1` and `vibe_errno`). `vibe_errno` is process-local
and not yet TLS. Successful operations do not clear it. Existing native
syscall IDs and raw negative errno conventions remain unchanged.

## Build and link from the repository root

```sh
make TARGET=qemu sdk
# or, with LLVM:
make TARGET=qemu sdk CROSS_COMPILE= CC_ARM='clang --target=aarch64-none-elf' LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy AR_ARM=llvm-ar
```

Include `vibe/libc.h` with `-Isdk/include -Inative/services-qemu`.
Build native apps with the same freestanding AArch64 flags as the existing
apps and link the object against `build/services-qemu/libvibe.a` using
`native/services-qemu/abi/user.ld` and `-nostdlib -z max-page-size=4096`.
Legacy executables can define `_start`; new applications define `main(int argc, char **argv, char **envp)` and link the supplied `crt-arm64.o`. The initial stack ABI includes arguments, environment and an AT_NULL terminator. No dynamic linker yet. The initial library implements string and
memory primitives, checked file/dir/seek/stat/link operations, wait/exit,
PTY creation and child stdio attachment, isatty and terminal dimensions.
The read/write wrappers can return short transfers; callers must loop.
The `VM_O_*` flags are native flags, not host POSIX O_* values.

`native/services-qemu/apps/posix-fixture.c` and `pty-echo.c` are real native
ELF examples linked against this library. Run the focused guest suite:

```sh
bash native/services-qemu/run-prebuilt.sh --posix
```

## Native path and terminal profile

- Per-process physical cwd; inherited by native spawn. Relative paths, `.`,
  `..`, intermediate symlinks and final symlink follow/nofollow resolution.
- Canonical paths and user strings remain limited to 63 bytes plus NUL and
  the current ASCII name alphabet. Symlink targets may be 1--59 bytes;
  targets are stored verbatim and interpreted in the system namespace.
  Fast symlinks are valid EXT4 inline symlink inodes; no long/block-backed
  symlinks yet. Links to non-existing targets and cycles can be stored;
  resolver limits traversal to 16 hops. Last-link unlink with open descriptors
  remains refused, and cwd references prevent directory removal/unmount.
- Four raw PTY pairs, two 512-byte FIFO queues each. Read/write blocks using
  the existing scheduler wait states, short I/O is supported, endpoint close
  drains queued peer data then reports EOF/EPIPE. Child attachment maps the
  slave to stdin/stdout/stderr, with reference-counted cleanup. Window size
  defaults to 24x80; both endpoints share the size, and the console reports
  a fixed 24x80. Optional canonical termios subset supports echo, editing, EOF and CR/LF conversion. No sessions, controlling terminal, process groups, SIGWINCH or job control yet.

The syscalls are declared in `native/services-qemu/abi/file_calls.h`.
The architecture-dependent `svc` shim lives in `sdk/src/syscall-arm64.c`;
future x86-64 work can preserve the public API with another shim.

## Experimental bulk additions

Build an independent native example on a Linux host with Clang/LLD or a GNU
AArch64 cross-toolchain; no kernel rebuild is required:

```sh
bash sdk/build-app.sh sdk/examples/hello.c hello.elf
```

The script uses the current build SDK if present, otherwise the packaged SDK.
To run the ELF it must be placed in the guest InitRAMFS or on a guest disk.
`vibe_malloc`, `vibe_calloc`, `vibe_realloc`, `vibe_free`, `vibe_getenv`,
`vibe_printf`, `vibe_snprintf` (integer/string subset) are native prefixed APIs.
The allocator and errno are not thread-safe. The current anonymous mapping
arena is 256 KiB per process. No POSIX binary compatibility is promised.

`vibe_spawn_suspended`, `vibe_share_child` and `vibe_child_control` permit
resident page grants to a stopped child. Grants are bounded and cannot be
upgraded. `vibe_restrict` irreversibly drops coarse capability classes, not
an identity or full sandbox. `vibe_udp_*` implements native nonblocking UDP
with explicit packet structs, not BSD sockets; retry EAGAIN. `vibe_getrandom`
reads bounded VirtIO entropy, also nonblocking. Native display calls are
exclusive, tile blits limited to 64 KiB, present returns EAGAIN until the
transfer/flush completes. `libvibeui.a` implements software surface rendering,
alpha blending and minimal z-order/focus/hit-test policies. See
`native/services-qemu/apps/desktop-demo.c` and `surface-client.c` for an example.
