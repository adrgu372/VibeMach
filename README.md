# VibeMach

**A small, native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W.**

VibeMach is an experimental hobby OS, not a Linux distribution. It has a custom ARM64 kernel/runtime, a lightweight desktop and native applications. Mach/Darwin provide architectural inspiration, not XNU or macOS compatibility.

## Latest release — VibeMach 0.6.1

[Download VibeMach 0.6.1 — QEMU and Raspberry Pi Zero 2 W](https://github.com/adrgu372/VibeMach/releases/tag/v0.6.1)

- **QEMU bundle** `VibeMach-QEMU-0.6.1.zip` — VibeBIOS kernel, clean EXT4 browser template with updated VibeWeb, launcher, relay/bridge and instructions.
- **QEMU browser image** `VibeMach-QEMU-0.6.1-Browser.img.xz` — complete clean EXT4 disk image with the updated VibeWeb binary at `/vibeweb`, start page `/disk/start.html` and `/ca.pem` (also in `qemu-image/`).
- **Raspberry Pi Zero 2 W image** `VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img.xz` — complete 256 MiB microSD image built with the modular Pi VibeBIOS drivers, updated browser, native-resolution desktop, Display settings, Wi-Fi/DHCP/DNS, USB HID, HDMI audio and V3D acceleration.
- **Source** `VibeMach-0.6.1-Source.zip` — complete updated source snapshot, build scripts, tests, precompiled ARM64 browser runtime, vendor notices and sanitized VibeAgent source (also committed to this repository).
- **Checksums** `SHA256SUMS.txt` — verify downloads with `sha256sum -c SHA256SUMS.txt`.

### What is included

- **VibeBIOS modularization (QEMU and Pi)**: hardware driver modules are separated from the common kernel behind validated versioned operation tables. QEMU and Pi use their own backend tables while TCP/IP, scheduler, authorization, IPC, locking and lifecycle stay in the common kernel. Pi modules are relocatable ARM64 objects (`vb-pi-platform.o`, net, storage, audio, display, input, entropy); `check-pi-bios.sh` verifies the boundaries.
- **VibeWeb performance with JavaScript active**: two parallel external script transfers with document order preserved, batched DOM/geometry synchronization to LibJS, single-pass RGBA resize, progressive preview capped at 192 KiB, and detailed litehtml profiling disabled by default unless `--timing` is used.
- **Network and loading improvements**: TCP RX window/ring 4→16 KiB per connection, MSS negotiated up to 1200 with 536 fallback, POSIX TCP reads up to 4096 bytes; viewport-priority image queue; connection reuse; bounded 3 MiB LRU RAM cache for public HTTPS images and scripts; sliding CSS discovery window with CSS-before-JS priority and one transport retry.
- **Robust CSS and navigation**: CSS wait budget 15 s, delayed CSS and @import regression tests, 404/206/HTML/JSON rejected as stylesheets, one retry for temporary document GET failures with 8 s first connect timeout / 15 s retry / shared 30 s budget, clearer DNS/TCP/TLS/first-byte diagnostics, without relaxing certificate verification.
- **VibeWeb rendering carried forward**: litehtml + libcurl/OpenSSL HTTPS, PNG/JPEG/GIF/BMP/SVG subset, gradients, opacity/masks/compositing, forms, links, LibJS SPA history/selectors/Web APIs/fetch/XHR, resizable desktop window, native surface up to 1920x1080, progressive plain/gzip loading and aligned click hit-testing.
- **VibeDesktop / VibeCalc / VibeTerm / Notepad / Unix tools / VibeAgent**: Display settings for resolution and FPS, native calculator rendering, interactive PTY terminal, dynamic 4 MiB UTF-8 editor, `/bin/vibeutils` coreutils and VibePkg PATH aliases, VibeAgent 0.1.0.

### Raspberry Pi Zero 2 W installation

Download the `.img.xz` asset from the release, then choose **Use custom** in Raspberry Pi Imager and select a spare microSD card. Flashing erases the selected card. The compressed image expands to 256 MiB. Instructions for desktop, terminal, Wi-Fi, VibeWeb, VibeAgent and QEMU acceptance tests are included in `raspberry-pi/README-Pi-Browser-VibeAgent.md` inside the source archive.

For QEMU, extract `VibeMach-QEMU-0.6.1.zip` and run:

```sh
python3 vibemach-cssfix/start.py --accel tcg --cores 2 --audio off
```

On Debian x86-64 AArch64 uses TCG; on an ARM64 host with working KVM, `--accel kvm` may be used. Optional host-side HTTPS relay check: `python3 vibemach-cssfix/start.py --web-check`. The launcher creates a fresh working disk from the clean template and never modifies the distributed template.

### Source and build

Extract `VibeMach-0.6.1-Source.zip` and follow its `README.md`, `raspberry-pi/README-Pi-Browser-VibeAgent.md`, `build-net-speed.sh`, `build-cssfix-kernel.sh` and `browser-port/BROWSER.md`. Host regression tests run with `VIBE_TEST_JOBS=4 sh host-tests/test-host.sh`.

See [release notes](RELEASE-NOTES.md) and [SHA-256 checksums](SHA256SUMS).

### Validation

- Host full suite: PASS, including CSS network/StyleFix, navigation ConnectFix, LoadSpeed cache, click/hit-test, JS bridge, HTTP, images, compositing, memory and recovery.
- QEMU NetSpeed benchmark: new kernel and rebuilt ARM64 VibeWeb booted; 1 MiB local HTTP transfer 886→348 ms; JavaScript script-order test PASS.
- QEMU clean artifact boot: VibeBIOS kernel reaches 1280x720 desktop; extracted bundle checksums and launcher diagnose PASS.
- Pi image acceptance in QEMU `raspi3ap`: desktop, USB console shortcut, interactive Dash, Nano save/readback, chmod/EXT4 permissions, VibeAgent/OpenSSL with BCM2837 entropy, VibeWeb render and clean shutdown PASS.
- `check-pi-bios.sh`: seven relocatable Pi modules, no direct kernel driver calls and no unresolved ELF symbols.
- Physical Pi Wi-Fi/DHCP, V3D/HDMI audio and external-site timings remain hardware-side checks; benchmark numbers are controlled local measurements, not promises for real sites.

### Limits

V3D currently covers offscreen probes, background tiles, TMU scale blit and display presentation; page-layer compositing remains CPU-rendered. WebP decoding is not implemented. LibJS/LibWeb remain partial ports, not general web compatibility; JavaScript execution is active and TLS verification is not relaxed. This is an experimental release; do not use untrusted pages or untrusted binaries.

The root-level `qemu/` and `raspberry-pi/` directories contain the updated 0.6.1 QEMU kernel/desktop/VibeBIOS/ports sources and the Raspberry Pi Zero 2 W source, boot files and kernel. The `legacy/`, `docs/` and `tools/` directories are preserved from the earlier public checkpoint; existing tags and Git history are retained.

VibeMach's own code is [GPL-3.0-only](LICENSE). Original VibeOS (MIT, copyright Kaan Senol) and independently licensed components retain their notices. Vendor boot and radio firmware are distributed unmodified solely for their intended hardware under separate upstream licenses included in the source archive.
