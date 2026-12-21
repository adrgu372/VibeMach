# VibeMach Native

Independent ARM64 kernel developed against QEMU `virt` on Cortex-A53. The
QEMU build uses the VibeMach Native v0.10.1 archive as its baseline. Its
known legacy ABI headers were replaced with standard ELF declarations and
a VibeMach trap frame. The original VibeOS kernel is preserved separately in `../legacy/VibeOS-original/`.

```sh
make TARGET=qemu
make TARGET=qemu test
make TARGET=qemu run
make TARGET=qemu image
make test-all
make size-check
make release
```

The standard build requires a GNU AArch64 cross-toolchain and Python 3. Tests also
require QEMU, e2fsck, and debugfs. Build products and logs are under
`build/services-qemu/`. Tests use generated or disposable copies of disk images.

The shared Pi target builds the same native kernel and userspace with a
BCM2837 platform layer. Build it with `make TARGET=pi` and run the
emulator suite from the [Pi port instructions](ports/pi/README.md).
`make check-pi-v3d` cross-compiles the VideoCore IV driver and runs its
control-list tests on the host. See [status](STATUS.md) and the
[system roadmap](../docs/ROADMAP.md).

## 0.16.0 import checkpoint

The user confirmed `[ALL] PASS VibeMach 0.14.8 QEMU + Linux filesystem checks`.
This batch starts several roadmap areas together: native CRT and arguments,
static SDK runtime, canonical PTYs, suspended child shared memory, monotonic
capability restriction, VirtIO entropy, native Ethernet/ARP/IPv4/ICMP/UDP,
VirtIO GPU 2D and input, and a userspace compositor/WM demo. It does NOT mean
all 0.15--0.18 roadmap requirements are complete. Host checks and ARM64
builds passed; all guest integration remains to be verified on QEMU.

```sh
bash native/services-qemu/run-prebuilt.sh       # one complete regression run
bash native/services-qemu/run-prebuilt.sh --bulk # just the new guest fixtures
bash native/services-qemu/run-desktop.sh        # optional interactive demo
```

The complete prebuilt test matrix is distributed in `VibeMach-QEMU-core-0.16.0.zip` (extract in a separate directory); the checked-in prebuilt files are a build subset.

In the interactive serial shell, type `run /bin/desktop-demo`. Drag the
windows with the mouse; Esc exits the demo. This is a fixed-resolution software
compositor demonstration, not yet a full desktop environment. The QEMU runner
uses temporary copies of test disks; it never accesses a real block device.
See [VibeSDK](sdk/README.md) for cross-compiling applications independently.

For a source rebuild:

```sh
make TARGET=qemu test-all
# LLVM alternative:
make TARGET=qemu CROSS_COMPILE= CC_ARM='clang --target=aarch64-none-elf' LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy AR_ARM=llvm-ar all host-test
```

The 1 MiB budget applies to the kernel core by default, not embedded userspace
or optional driver payloads. Adjust `CORE_BUDGET_BYTES` if justified;
`BOOT_BUDGET_BYTES` defaults to 0 (disabled). See STATUS.md for limitations.
