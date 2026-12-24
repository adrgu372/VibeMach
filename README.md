# VibeMach

**A small, native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W.**

VibeMach is an experimental hobby OS, not a Linux distribution. It has a custom ARM64 kernel/runtime, a lightweight desktop and native applications. Mach/Darwin provide architectural inspiration, not XNU or macOS compatibility.

## Latest release — VibeMach 0.6

[Download VibeMach 0.6 — QEMU and Raspberry Pi Zero 2 W](https://github.com/adrgu372/VibeMach/releases/tag/v0.6)

- **QEMU bundle** `VibeMach-QEMU-0.6.zip` — runnable kernel, persistent disks, launchers, VibeWeb browser and VibeAgent package.
- **QEMU browser image** `VibeMach-QEMU-0.6-Browser.img.xz` — complete EXT4 disk image with VibeWeb installed as a desktop app at `/disk/vibeweb`, start page `/disk/start.html` and `/ca.pem` (also in `qemu-image/`).
- **Raspberry Pi Zero 2 W image** `VibeMach-Raspberry-Pi-Zero-2-W-0.6-Browser-VibeAgent-Terminal-Notepad.img.xz` — complete 256 MiB microSD image with the 0.4.8 hardware driver tree, native-resolution desktop, Display settings, Wi-Fi/DHCP/DNS, USB HID, HDMI audio and V3D acceleration.
- **Source** `VibeMach-0.6-Source.zip` — complete source snapshot, tests, vendor notices and build scripts (also committed to this repository).
- **Checksums** `SHA256SUMS.txt` — verify downloads with `sha256sum -c SHA256SUMS.txt`.

### What is included

- **VibeWeb** — native ARM64 browser built on litehtml + libcurl/OpenSSL + FreeType/HarfBuzz, with HTTP/HTTPS and certificate verification, PNG/JPEG/GIF/BMP/SVG subset, gradients, opacity/masks/compositing and a LibJS bridge over the litehtml DOM. It is a normal desktop window in the **Start** menu with title bar minimize/maximize/close, moving and resizing. The shared surface now renders natively up to 1920x1080, so maximizing the window keeps text and images sharp; the default window remains 1280x720. Pages render progressively while they download (including gzip/deflate streaming), with progress shown in the toolbar. Click hit-testing is aligned with the painted layout, including pointer-events, clipping, transforms and links containing child elements.
- **VibeDesktop** — resolution/FPS settings persisted in `/disk/.desktop.cfg`, native-resolution rendering on Raspberry Pi (no blurry logical downscale), responsive launcher/dock/windows and applications fitted to the selected resolution. Restart and shutdown use the Pi PM watchdog path.
- **VibeCalc** — isolated calculator process with a native desktop-rendered, sharp interface at any window size.
- **VibeTerm** — interactive PTY terminal with job control, stdin/stdout/stderr inheritance, canonical/raw modes, ANSI/VT100, alternate screen, scrollback, resize and UTF-8. Dash, Nano and VibeAgent work interactively.
- **Notepad / VibeStudio** — dynamic heap-backed editing up to 4 MiB, UTF-8 text and diacritics, syntax highlighting for C/C++, Shell, Makefile and JSON.
- **Unix tools** — `/bin/vibeutils` provides common commands (`ls`, `cat`, `cp`, `mv`, `rm`, `mkdir`, `grep`, `chmod`, `find`, `seq`, `sort`, `wc`, `stat`, `which`, and more). Active VibePkg executables are resolved through PATH and `/bin/NAME` aliases.
- **VibeAgent 0.1.0** — native OpenAI-compatible agent CLI with local tools, HTTPS verification and Dash command execution.
- **Raspberry Pi Zero 2 W hardware** — SDHOST read/write, EXT4/JBD2, V3D TMU-accelerated presentation blit with CPU fallback, mailbox framebuffer double-buffering, HDMI console, DWC2 USB HID including Report Protocol mouse wheel/wide-axis parsing, built-in CYW43 firmware/NVRAM/CLM, Wi-Fi/DHCP/DNS, hardware RNG and HDMI audio.

### Raspberry Pi Zero 2 W installation

Download the `.img.xz` asset from the release, then choose **Use custom** in Raspberry Pi Imager and select a spare microSD card. Flashing erases the selected card. The compressed image expands to 256 MiB. Instructions for desktop, terminal, Wi-Fi, VibeWeb, VibeAgent and QEMU acceptance tests are included in `raspberry-pi/README-Pi-Browser-VibeAgent.md` inside the source archive.

For QEMU, extract `VibeMach-QEMU-0.6.zip` and follow `README.md` inside it, or use the standalone `qemu-image/VibeMach-QEMU-0.6-Browser.img.xz` with `kernel.img` from the bundle. `python3 run-qemu.py --developer` selects the browser-ready disk automatically and creates a fresh `data-browser-059-window.ext4` on first launch (older persistent disks are left untouched); open **Start → VibeWeb** (or press Meta and type `vibeweb`); it opens as a resizable window with minimize/maximize/close controls. Typical launch:

```sh
sh vibeweb.sh --interactive
sh vibeweb.sh --browse https://example.com/ --interactive
python3 run-qemu.py --developer
```

### Source and build

Extract `VibeMach-0.6-Source.zip` and follow its `README.md`, `raspberry-pi/README-Pi-Browser-VibeAgent.md`, `README-UNIX-0.4.2.md` and `browser-port/BROWSER.md`. Host tests and QEMU checks are included. Raspberry Pi image rebuilding uses `./build-pi-browser.sh`, the local `vibeagent/` source and the `developer-full/unix-ready.ext4` fallback.

See [release notes](RELEASE-NOTES.md) and [SHA-256 checksums](SHA256SUMS).

### Validation and limits

Host desktop/resolution tests passed for 1920x1080, 1280x720, 1024x768 and 640x480; browser host suites passed including click regression; QEMU tests passed for VibeWeb as a desktop window, maximize/close, keyboard forwarding, click targets and JavaScript child links, and slow plain/gzip progressive loading. The Raspberry Pi image was rebuilt and sanitized for this release; physical Pi Wi-Fi/DHCP, V3D and HDMI audio remain hardware-side checks. V3D acceleration currently covers offscreen probes, background tiles and display presentation blit; page-layer compositing remains CPU-rendered. WebP decoding is not implemented and LibJS remains partial, not general web compatibility.

The root-level `qemu/` and `raspberry-pi/` directories contain the 0.6 QEMU kernel/desktop/ports sources and the Raspberry Pi Zero 2 W source, boot files and kernel. The `legacy/`, `docs/` and `tools/` directories are preserved from the earlier public checkpoint; existing tags and Git history are retained.

### License and limitations

VibeMach's own code is [GPL-3.0-only](LICENSE). Original VibeOS (MIT, copyright Kaan Senol) and independently licensed components retain their notices. Vendor boot and radio firmware are distributed unmodified solely for their intended hardware under separate upstream licenses included in the source archive. This is an experimental release; full POSIX, OpenGL ES, Bluetooth and Linux compatibility are not claimed. Use backups and disposable media.
