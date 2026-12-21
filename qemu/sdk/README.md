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
alpha blending and minimal z-order/focus/hit-test policies.

VibeWindowServer and its clients use `vibe/window.h` and the SDK's Mach
port wrappers. The server launches each client suspended, maps one
resident surface into it, grants a SEND right and resumes it. The client
publishes its pixels before sending the readiness message. The launch
protocol currently serves a fixed pair of demo clients. See
`native/services-qemu/apps/windowserver.c` and `surface-client.c`.

## Local application packages

`python3 sdk/tools/vibepkg.py demo 1.0.0 demo.elf demo.vpk` creates a
bundle for a static ARM64 ELF up to 256 KiB. Package names use lowercase
letters, digits and hyphens. Versions use the three numeric SemVer fields.
The SHA-256 digest covers the metadata and the payload. This local format
provides integrity checks. VibeUpdate adds signature verification for the
same local application format.
[SHA-256 standard](https://doi.org/10.6028/NIST.FIPS.180-4) · [Semantic Versioning](https://semver.org/)

From the VibeMach shell with a writable EXT4 volume:

```text
run /bin/vibepkg install /disk/demo.vpk
run /bin/vibepkg list
run /bin/vibepkg run demo
run /bin/vibepkg activate demo 1.0.0
```

VibePkg creates each version in one journaled operation and refuses
reinstallation with different bytes. It changes the active-version record
after installing or comparing the complete executable. Previous versions
remain available.

## Signed local application updates

`python3 sdk/tools/vibeupdate.py sign release-ed25519.pem demo.vpk demo.vup`
signs a bundle with an existing Ed25519 private key using OpenSSL. Export the
corresponding 32-byte public key with
`python3 sdk/tools/vibeupdate.py public release-ed25519.pem vibeup.pub`.

The guest checks `/etc/vibeup.pub` in InitRAMFS, then `/boot/vibeup.pub`
on the Pi boot volume. An operator can also supply a trusted key explicitly.
Apply an older signed bundle through the same command to roll back.

```text
run /bin/vibeupdate verify-update /disk/demo.vup /disk/vibeup.pub
run /bin/vibeupdate apply /disk/demo.vup /disk/vibeup.pub
```

The verifier checks a signature over the VibeUpdate v1 domain and the
VPKG digest, then uses the VibePkg journaled install path.
[Upstream Ed25519 verifier](https://monocypher.org/manual/ed25519)

## Desktop preferences

Use `run /bin/vibesettings show`, `run /bin/vibesettings set language ro`,
`run /bin/vibesettings set theme light` or
`run /bin/vibesettings set wallpaper solid`. The available values are
`en` and `ro`, `dark` and `light`, and `gradient` and `solid`. The
`reset` command restores the defaults. VibeSettings writes
`/disk/desktop.cfg` on writable EXT4. On the shared Pi kernel,
`/boot/desktop.cfg` can provide the preferences when the EXT4 file is absent.

Applications with the display capability can use `vibe_clipboard_set`
and `vibe_clipboard_get` for up to 4096 bytes shared inside the guest.
A zero-capacity read returns the current size. A zero-byte write clears
the clipboard.
