# Roadmap

- **0.11:** The transport, scheduler wait queue, serialized filesystem worker,
  writeback cache and I/O cancellation are implemented. The 1-, 2- and 4-core
  regression matrix passed at 128 and 512 MiB.
- **0.12:** FDT discovery and the initial VibeKit registry are validated.
  A bounded DMA allocator and an independent VirtIO entropy driver are
  integrated. Runtime hotplug and supported suspend/resume remain open.
- **0.13–0.14:** Mach lifecycle and IPC completion and expanded journaled EXT4.
  0.14.4 adds 256 KiB mutations and one external extent leaf; 0.14.4.1 fixes
  EL0 VM dispatch; full QEMU/e2fsck passed on the user host. 0.14.5 adds
  bounded multigroup allocation and journal recovery (two-group host tests
  passed; full user QEMU suite passed). 0.14.6 adds 64-bit file sizes and
  streamed range writes, sparse truncate and copy; full user QEMU suite passed.
  0.14.7 removes fixed group/extent ceilings in the supported 32-bit profile,
  adds regular hard links and open-alias unlink; full user QEMU suite passed.
  0.14.8 adds fast symlinks, cwd, initial native VibeSDK and raw PTYs with
  child stdio and window size. User confirmed full QEMU/e2fsck PASS.
  Last-link orphan recovery, dynamic namespace and job control remain open. Complete EXT4 checksums/revoke and 64bit/huge_file support
  separately, with crash regressions.
- **0.15–0.17:** v0.16.0 bulk candidate implements a native CRT/SDK runtime,
  canonical PTY, operation-class restrictions, RNG, static IPv4 and UDP.
  Host tests/build pass; QEMU pending. Full POSIX, UID/GID/doas, TCP/DHCP/DNS/TLS,
  sandbox and native package manager remain open.
- **0.18:** v0.16.0 bulk candidate starts QEMU GPU 2D/input and a userspace
  compositor demo with shared child surface. Hardware guest validation,
  proper multi-client protocol, replaceable WM API and full desktop remain open.
- **0.19:** Implement the native Raspberry Pi HAL and integrate the prepared
  VideoCore IV driver and the approved CYW43/Arasan and DWC2/HID sources.
  All other platform and kernel code is implemented within VibeMach Native.
- **0.20–1.0:** Bootable images, benchmarking, stability and device validation.

## Cross-platform and developer ecosystem direction

ARM64/Raspberry Pi is the first platform; keep generic subsystems independent
of architecture so x86-64 can follow. Target a compact 1 MiB kernel core,
allowing larger configurations and optional modules when justified. Design
public, versioned POSIX and SDK interfaces, VibePkg with per-user and system
installs, doas-style privilege elevation, and an isolated graphical stack with
replaceable window managers, compositors and desktop environments. Plan for
native/remote AI tools, PTYs, Git, TLS, Rust and sandbox capabilities. GPU
backends should share one public buffer/synchronization API (VC4 and VirtIO
first, Intel HD 530 and AMD Polaris later); GPU drivers and Mesa are future
work, not current features.
