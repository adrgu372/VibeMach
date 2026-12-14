# VibeMach

**A small, native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W.**

VibeMach is an experimental hobby OS, not a Linux distribution. It has a custom ARM64 kernel/runtime, a lightweight desktop inspired by KDE Plasma, native applications, filesystem and device drivers. Mach/Darwin are architectural inspiration; no claim of XNU or macOS compatibility is made.

## Current checkpoints

| Target | Version | Status |
| --- | --- | --- |
| QEMU ARM64 `virt` | Native kernel 0.16.0 + desktop 0.3 | Core regression and interactive storage tested; Full HD desktop and partial VirtIO GPU transfers |
| Raspberry Pi Zero 2 W | 0.2.2 | Single-core Pi runtime; Full HD desktop, MMU/cache, USB HID, FAT32, BCM43436 Wi-Fi, WPA2, DHCP and read-only SSH tested by the project owner on physical hardware |

The Pi checkpoint is **not** yet the QEMU kernel's complete SMP/VM/process-isolation port. V3D hardware test support is separate from the CPU-rendered desktop. SSH is an experimental, key-only diagnostic server; use only on an isolated trusted LAN. Do not expose it to the Internet. Window dragging, USB reconnects, and full graphics acceleration remain open work.

The release includes the previously hardware-tested Pi binary as a fallback and a newly compiled build with the VibeMach name. The latter was not run on the Pi in the packaging environment. See [validation](docs/VALIDATION.md).

## Quick start: QEMU

Download `VibeMach-QEMU-0.16.0.zip` from Releases. On Debian/Ubuntu/Mint:

```sh
sudo apt install qemu-system-arm qemu-system-gui python3 unzip
unzip VibeMach-QEMU-0.16.0.zip
cd VibeMach-QEMU-0.16.0
bash run.sh
```

At `vm>` enter `run /disk/bin/desktop`. The EXT4 image already contains the native desktop ELF. It is persistent; back it up before experimenting. Esc leaves the desktop, then `exit` shuts down. `Ctrl+Alt+G` releases the mouse in GTK QEMU.

The full original 0.16.0 regression package is also provided as `VibeMach-QEMU-core-0.16.0.zip`, with all prebuilt test disks. Unpack it in a separate directory and use `bash native/services-qemu/run-prebuilt.sh`.

## Quick start: Raspberry Pi Zero 2 W

Download `VibeMach-RPi-Zero2W-0.2.2.zip` from Releases. This contains the native boot image, a known-good checkpoint and a clean SD-card image builder.

```sh
sudo apt install curl dosfstools mtools python3 unzip
unzip VibeMach-RPi-Zero2W-0.2.2.zip
cd VibeMach-RPi-Zero2W-0.2.2
bash build-sd.sh
```

The builder downloads the board boot firmware and BCM43436 radio firmware from their respective upstream repositories, then creates `VibeMach-Zero2W-SD.img` (129 MiB). **It never writes to a physical device.** Write the resulting complete image to a spare microSD card using GNOME Disks or Raspberry Pi Imager's custom-image option. This erases the selected card. See the release README for the `--tested` fallback and SSH setup.

For an existing VibeMach/VibePi card, replace only `vibepi8.img` (after backup); preserve `config.txt`, Wi-Fi firmware, documents and locally generated SSH host identity. Existing Full HD configuration is required. The historical boot filename is kept for compatibility.

## Source tree and builds

| Directory | Contents |
| --- | --- |
| `qemu/native/services-qemu/` | Native kernel, storage, IPC, VM, SMP, VirtIO and regression tests |
| `qemu/sdk/` | Native ARM64 application SDK and runtime |
| `qemu/VibeDesktopKDE/` | Full HD compositor, window manager, desktop applications, kernel overlay and tests |
| `qemu/VibeNote/` | Standalone native editor, original source and tests |
| `raspberry-pi/` | Zero 2 W boot/runtime, SDHOST/FAT32, DWC2 USB, CYW43 SDIO/WLAN, V3D tests, compositor, SSH/RNG |
| `legacy/VibeOS-original/` | Original VibeOS source snapshot and its third-party sources, with attribution and original licenses |
| `tools/` | Release/SD-image utilities |

```sh
# QEMU base (see qemu/README.md for cross-toolchain and full tests)
cd qemu
make TARGET=qemu
bash VibeDesktopKDE/rebuild.sh
bash VibeDesktopKDE/test-host.sh
cd ../raspberry-pi
bash build.sh
bash test-host.sh
```

QEMU's desktop overlay builds against the included 0.16.0 SDK and initramfs. The checked-in `qemu/prebuilt/v0.16.0/` is a small build subset; the separate core release ZIP contains the full regression assets. The two targets deliberately use different runtimes today.

## License and credits

VibeMach's own code and modifications are released under **GNU GPL version 3 only (GPL-3.0-only)**. See [LICENSE](LICENSE) and [NOTICE](NOTICE.md). VibeOS is the original MIT-licensed upstream project by Kaan Senol. Its copyright and license notices and those of independent dependencies are retained. External Raspberry Pi and wireless firmware are downloaded separately and are not relicensed under GPL-3.0.

This is an experimental system, provided without warranty. Use disposable storage, keep backups, and expect incomplete drivers and APIs.

To regenerate the standalone release ZIPs from the included binaries (Linux host):

```sh
sudo apt install build-essential libext2fs-dev e2fsprogs zip
bash tools/build-release.sh
```
