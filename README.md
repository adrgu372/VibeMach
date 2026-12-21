# VibeMach

**A small, native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W.**

VibeMach is an experimental hobby OS, not a Linux distribution. It has a custom ARM64 kernel/runtime, a lightweight desktop and native applications. Mach/Darwin provide architectural inspiration, not XNU or macOS compatibility.

## Latest release — VibeMach 0.5.9

[Download VibeMach 0.5.9 — QEMU and Raspberry Pi Zero 2 W](https://github.com/adrgu372/VibeMach/releases/tag/v0.5.9)

- **QEMU bundle** `VibeMach-QEMU-0.5.9.zip` — runnable kernel, persistent disks, launchers, VibeWeb browser and VibeAgent package.
- **Raspberry Pi Zero 2 W image** `VibeMach-Raspberry-Pi-Zero-2-W-0.5.9-Browser-VibeAgent-Terminal-Notepad.img.xz` — complete 256 MiB microSD image with the 0.4.8 hardware driver tree, Full HD desktop, Wi-Fi/DHCP/DNS, USB HID, HDMI audio and V3D probe.
- **Source** `VibeMach-0.5.9-Source.zip` — complete source snapshot, tests, vendor notices and build scripts (also committed to this repository).
- **Checksums** `SHA256SUMS.txt` — verify downloads with `sha256sum -c SHA256SUMS.txt`.

### What is included

- **VibeWeb** — native ARM64 browser built on litehtml + libcurl/OpenSSL + FreeType/HarfBuzz, with libcurl HTTP/HTTPS and certificate verification, PNG/JPEG/GIF/BMP/SVG subset, gradients, opacity, masks and compositing, and a LibJS bridge over the litehtml DOM. The older LibWeb/LibJS local engine remains available for `--page` tests.
- **VibeTerm** — interactive PTY terminal with job control, stdin/stdout/stderr inheritance, canonical/raw modes, ANSI/VT100, alternate screen, scrollback, resize and UTF-8. Dash, Nano and VibeAgent work interactively.
- **Notepad / VibeStudio** — dynamic heap-backed editing up to 4 MiB, UTF-8 text and diacritics, syntax highlighting for C/C++, Shell, Makefile and JSON.
- **Unix tools** — `/bin/vibeutils` provides common commands (`ls`, `cat`, `cp`, `mv`, `rm`, `mkdir`, `grep`, `chmod`, `find`, `seq`, `sort`, `wc`, `stat`, `which`, and more). Active VibePkg executables are resolved through PATH and `/bin/NAME` aliases.
- **VibeAgent 0.1.0** — native OpenAI-compatible agent CLI with local tools, HTTPS verification and Dash command execution.

### Raspberry Pi Zero 2 W installation

Download the `.img.xz` asset from the release, then choose **Use custom** in Raspberry Pi Imager and select a spare microSD card. Flashing erases the selected card. The compressed image expands to 256 MiB. Instructions for desktop, terminal, Wi-Fi, VibeWeb, VibeAgent and QEMU acceptance tests are included in `raspberry-pi/README-Pi-Browser-VibeAgent.md` inside the source archive.

For QEMU, extract `VibeMach-QEMU-0.5.9.zip` and follow `README.md` inside it. Typical launch:

```sh
sh vibeweb.sh --interactive
sh vibeweb.sh --browse https://example.com/ --interactive
python3 run-qemu.py --developer
```

### Source and build

Extract `VibeMach-0.5.9-Source.zip` and follow its `README.md`, `raspberry-pi/README-Pi-Browser-VibeAgent.md`, `README-UNIX-0.4.2.md` and `browser-port/BROWSER.md`. Host tests and QEMU checks are included. Raspberry Pi image rebuilding uses `./build-pi-browser.sh`, the local `vibeagent/` source and the `developer-full/unix-ready.ext4` fallback.

See [release notes](RELEASE-NOTES.md) and [SHA-256 checksums](SHA256SUMS).

### Validation and limits

Host tests passed for the desktop/VT terminal, dynamic Notepad, PTY/termios, coreutils applets and shell resolution. QEMU developer and Unix suites passed. The Raspberry Pi image passed the `raspi3ap` acceptance test for default desktop, USB keyboard shortcut to console, interactive Dash, Nano save/readback, chmod/ext4 permissions, VibeAgent config/OpenSSL initialization, VibeWeb rendering and clean shutdown, and it was verified through the desktop terminal with `dash -i`. Physical Wi-Fi association/DHCP, V3D and HDMI audio require confirmation on Raspberry Pi Zero 2 W hardware; V3D 2D compositing is still future work and WebP remains unsupported in the browser.

The original root-level `qemu/`, `raspberry-pi/`, `legacy/`, `docs/` and `tools/` directories are preserved as the earlier public checkpoint (QEMU 0.16.0 and Pi 0.2.2); they are **not** the 0.5.9 source tree. Existing tags and Git history are retained.

### License and limitations

VibeMach's own code is [GPL-3.0-only](LICENSE). Original VibeOS (MIT, copyright Kaan Senol) and independently licensed components retain their notices. Vendor boot and radio firmware are distributed unmodified solely for their intended hardware under separate upstream licenses included in the source archive. This is an experimental release; full POSIX, OpenGL ES, Bluetooth and Linux compatibility are not claimed. Use backups and disposable media.
