# VibeMach 0.4.8 — Raspberry Pi Zero 2 W Hardware & Unix Preview

A cumulative native ARM64 release for Raspberry Pi Zero 2 W. VibeMach is a hobby operating system with its own kernel and desktop, not a Linux distribution.

## What's new since the previous public checkpoint

- Full HD desktop (1920×1080 on compatible HDMI displays), local HDMI shell when exiting the desktop, USB keyboard and mouse through an OTG hub.
- Native HDMI audio, volume controls, and experimental VideoCore IV/V3D acceleration.
- CYW43 SDIO Wi-Fi, WPA2, DHCP and embedded BCM43436F firmware, NVRAM and regulatory CLM data; no external FAT filename dependency.
- Reduced mouse latency after Wi-Fi association: asynchronous RSSI polling and bounded radio work between input/UI updates.
- USB HID report-length fixes: no phantom wheel events from short or unverified reports. VibeFiles hover/scroll and volume-slider behavior corrected.
- Unix developer preview: EXT4 storage, native POSIX/musl work, Dash, GNU Make, ncurses, Nano, TinyCC, VPKG and VibeStudio.

## Assets

- **VibeMach-Raspberry-Pi-Zero-2-W-0.4.8.img.xz** — complete bootable microSD image (256 MiB uncompressed). Flash via Raspberry Pi Imager, "Use custom", on a spare card. Flashing erases the selected card.
- **VibeMach-0.4.8-VibeFiles-HID-Fix.zip** — incremental kernel-only update for an existing 0.4.7 installation. Back up the old kernel first; preserve config, user data and firmware license.
- **VibeMach-Raspberry-Pi-Zero-2-W-0.4.8-Source.zip** — cumulative source, reproducible build instructions, upstream sources, tests and firmware notices.
- **SHA256SUMS** — verify downloaded assets with `sha256sum -c SHA256SUMS`.

## Validation and limits

The project maintainer confirmed Full HD, working HDMI audio and Wi-Fi, GPU self-tests, and subsequently confirmed the 0.4.8 mouse/UI fix on physical Pi Zero 2 W hardware. Host and QEMU regressions verified HID normalization, stable VibeFiles pane pixels across mouse movement, deferred Full HD boot and Wi-Fi initialization up to the emulator's unimplemented physical radio. The bundled SD image was generated from the same tested kernel; it has not been separately re-flashed on hardware in the packaging environment.

This is an experimental preview, not full POSIX or Linux compatibility. OpenGL ES, Bluetooth, complete HID report-descriptor support and production-grade security are not promised. Wheel support may be disabled for unverified HID report formats. Vendor boot and radio firmware remain under their respective licenses and are intended only for the corresponding hardware.

Project code: GPL-3.0-only; independent upstream components retain their own licenses. Use backups and disposable test storage.
