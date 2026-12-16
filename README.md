# VibeMach

**A small, native ARM64 operating system for Raspberry Pi Zero 2 W and QEMU.**

VibeMach is an experimental hobby OS, not a Linux distribution. It has a custom ARM64 kernel/runtime, a lightweight desktop and native applications. Mach/Darwin provide architectural inspiration, not XNU or macOS compatibility.

## Latest release — VibeMach 0.4.8

[Download VibeMach 0.4.8 — Raspberry Pi Zero 2 W](https://github.com/adrgu372/VibeMach/releases/tag/v0.4.8)

- Full HD desktop and local HDMI console.
- HDMI audio and experimental VideoCore IV/V3D graphics.
- SDIO Wi-Fi, WPA2, DHCP and embedded matching radio firmware.
- Improved USB mouse responsiveness; fixed ghost scrolling in VibeFiles and audio volume controls.
- Native Unix tools: Dash, GNU Make, ncurses, Nano, TinyCC, VPKG and VibeStudio.

### Install on Raspberry Pi Zero 2 W

Download the `.img.xz` asset from Releases, then choose **Use custom** in Raspberry Pi Imager and select a spare microSD card. Flashing erases the selected card. The compressed image expands to 256 MiB.

For a working 0.4.7 installation, use the smaller kernel-only patch instead. Back up the original kernel and retain your configuration and data.

### Source and build

The complete 0.4.8 source kit is the [source archive](VibeMach-Raspberry-Pi-Zero-2-W-0.4.8-Source.zip) committed to this repository and attached to the release. Extract it and follow its README and build/test scripts. It contains the common native runtime and Raspberry Pi port, desktop, Unix development tools and independent firmware notices.

See [release notes](RELEASE-NOTES.md) and [SHA-256 checksums](SHA256SUMS).

The original root-level `qemu/`, `raspberry-pi/`, `legacy/`, `docs/` and `tools/` directories are preserved as the earlier public checkpoint (QEMU 0.16.0 and Pi 0.2.2); they are **not** the 0.4.8 build tree. Existing tags and Git history are retained. The earlier root-level documentation can also be found in Git history.

### License and limitations

VibeMach's own code is [GPL-3.0-only](LICENSE). Original VibeOS (MIT, copyright Kaan Senol) and independently licensed components retain their notices. Firmware is distributed unmodified solely for its intended hardware under separate upstream licenses included in the 0.4.8 package. This is a hardware and Unix preview; full POSIX, OpenGL ES, Bluetooth and Linux compatibility are not claimed. Use backups and disposable media.
