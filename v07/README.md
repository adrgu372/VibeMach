# VibeMach 0.7 preview

This branch builds the complete source snapshot stored in the repository. The
top-level QEMU and Pi binaries still belong to 0.6.1. Use a fresh checkout.

## One build for QEMU and Pi Zero 2 W

On Linux install the 0.6.1 cross-build tools (AArch64 GCC and binutils, Clang++
and LLD, make, Python 3 with Pillow (python3-pil), patch, unzip, xz, e2fsprogs, dosfstools and mtools).
The account builder uses libxcrypt with bcrypt. Tests also use QEMU System ARM,
pexpect and Pillow. Use a path without spaces.

```sh
bash v07/prepare.sh adrian
cd VibeMach-0.7-preview/VibeMach-0.6.1
bash v07/run.sh
```

Replace adrian or add more usernames separated by spaces. The script verifies
the source archive, extracts it into a new private directory, applies engine.patch and platform.patch
and builds both targets. It prompts twice per password, starting with root.
Use unique test passwords of 1–72 printable ASCII characters. No default
credentials are built in. UID 0 is root. UID/GID 1000 onwards follow argument
order. Keep this order when rebuilding for an existing disk. The system uses
one local session per boot. On HDMI or in the QEMU window, the first normal
account is preselected. Use arrows or Tab to change accounts, including root.
Type the password on a US-layout keyboard. Backspace edits, Esc clears, Enter
submits. The prompt masks input. Console boots retain serial authentication.
Use long, unique passwords even though a single character is now accepted. The launcher retains
out-0.7/session.ext4 across restarts. It uses direct QEMU networking.

The Pi image is out-0.7/VibeMach-0.7-preview-Pi.img.xz. Test with a spare
microSD. Keep the output directory private. The read-only RAMFS contains
bcrypt verifiers with work factor 12, which are also embedded in both kernels.
Rebuild in a fresh directory to change passwords or accounts. There is no
online passwd command or SSH password login.

## Upgrade a completed 0.7 console or GUI build

From the checkout run:

```sh
git pull --ff-only
bash v07/gui.sh adrian
bash v07/run.sh
```

Choose new passwords for root and all listed users. The upgrade reuses
the built browser and creates out-0.7-plasma beside out-0.7 and any existing out-0.7-gui. The launcher
uses the GUI build and a fresh session disk. Previous session files remain
on the old disk. The Pi image is out-0.7-plasma/VibeMach-0.7-Plasma-Pi.img.xz.
Write it to a spare microSD to avoid erasing existing data.

## Desktop controls

* The graphical login uses antialiased glyphs from the bundled DejaVu fonts.
  Click the arrows to switch accounts and the password arrow to sign in.
* Scan in the network tray or Network window. Drag the thumb or scroll the
  wheel to browse up to 64 access points, four per view. The window also
  supports Home, End, Page Up and Page Down. Legacy clients still receive
  at most 12 results.
* Right-click the desktop and choose Desktop Settings → Date & Time.
  The active desktop can set the system clock, including for a normal account.
  UTC is stored internally. Display defaults to Bucharest with EU summer time.
  Adjust the six fields with + and - and click Apply manually to suspend
  synchronization. Reset reloads the fields. Sync now re-enables SNTP.
  On reboot the clock preferences return to automatic and Bucharest.
* After login the desktop attempts SNTP over IPv4 UDP port 123 with
  162.159.200.1 and 162.159.200.123, retrying after timeouts and refreshing
  hourly after success. This is unauthenticated time. Use a trusted network.
  Manual updates do not write a hardware RTC.

## Reproducing tests

Run bash v07/prepare.sh without names to extract and patch only. From inside
the prepared VibeMach-0.6.1 directory run the following commands.

```sh
cc -std=gnu11 -O1 -fno-builtin -Isource/qemu/sdk/include -Isource/qemu/native/services-qemu -Isource/qemu/VibeDesktopKDE v07/test-controls.c -o /tmp/vm-controls
/tmp/vm-controls
bash v07/test.sh
python3 v07/test-gui.py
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
