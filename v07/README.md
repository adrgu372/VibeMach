# VibeMach 0.7 preview

This branch builds the complete source snapshot stored in the repository. The
top-level QEMU and Pi binaries still belong to 0.6.1. Use a fresh checkout.

## One build for QEMU and Pi Zero 2 W

On Linux install the 0.6.1 cross-build tools (AArch64 GCC and binutils, Clang++
and LLD, make, Python 3, patch, unzip, xz, e2fsprogs, dosfstools and mtools).
The account builder uses libxcrypt with bcrypt. Tests also use QEMU System ARM,
pexpect and Pillow. Use a path without spaces.

```sh
bash v07/prepare.sh adrian
cd VibeMach-0.7-preview/VibeMach-0.6.1
bash v07/run.sh
```

Replace adrian or add more usernames separated by spaces. The script verifies
the source archive, extracts it into a new private directory, applies engine.patch
and builds both targets. It prompts twice per password, starting with root.
Use unique test passwords of 12–72 printable ASCII characters. No default
credentials are built in. UID 0 is root. UID/GID 1000 onwards follow argument
order. Keep this order when rebuilding for an existing disk. The system uses
one local session per boot. Log in on the serial console before the desktop
starts. QEMU uses the terminal that launched it. The launcher retains
out-0.7/session.ext4 across restarts. It uses direct QEMU networking.

The Pi image is out-0.7/VibeMach-0.7-preview-Pi.img.xz. Test with a spare
microSD. Keep the output directory private. The read-only RAMFS contains
bcrypt verifiers with work factor 12, which are also embedded in both kernels.
Rebuild in a fresh directory to change passwords or accounts. There is no
online passwd command, graphical greeter or SSH password login.

## Reproducing tests

Run bash v07/prepare.sh without names to extract and patch only. From inside
the prepared VibeMach-0.6.1 directory run the following commands.

```sh
bash v07/test.sh
bash v07/web-test.sh /tmp/v07-web-test
```

The SDK suite builds a temporary kernel and uses disposable disks. It includes
the legacy pthread smoke test, CPU affinity with 1/2/4 CPUs, all alpha values
against a scalar reference, rwlocks, spinlocks, once, thread destructors,
semaphores and deferred cancellation. The login test uses random temporary
passwords, wrong-password rejection, fork inheritance, passwd/group lookup,
and permission checks across three boots. The web tests use a temporary preview
kernel without a login prompt and run at 512 MiB.

## Scope

* The existing SMP scheduler now exposes getcpu and per-thread affinity to musl.
  Threads inherit the creator's mask. The target TID must belong to the caller's
  process. Changing a running remote thread's mask takes effect at reschedule.
  CPU count stays limited to four. Full POSIX conformance remains open, including
  fork/exec with live sibling threads, process-shared primitives and robust
  owner-death semantics.
* VibeWeb blends translucent rectangular spans using ARM NEON in groups of
  eight with a scalar tail. Define VIBEWEB_SCALAR for the reference path.
  Pi display presentation retains the existing V3D blit and CPU fallback.
  There is no new GPU rasterizer or WebGL. Measure performance on real hardware.
* Credentials are inherited on spawn/fork, shared by threads and retained on
  exec. File modes and ownership cover regular EXT4 opens, copies, chmod and
  selected metadata operations. Ordinary accounts lose mount and power control.
  Newly linked musl programs see the current UID/GID. Old statically linked
  binaries may still report 1000. The developer build without a login RAMFS
  retains its compatibility profile. Directory traversal, shared storage,
  IPC, device access and remote services still need an isolation review.
  Use only on a trusted test system with non-sensitive data.
