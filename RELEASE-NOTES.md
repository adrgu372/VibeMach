# VibeMach 0.6.1 — QEMU & Raspberry Pi Zero 2 W

Cumulative native ARM64 release for QEMU and Raspberry Pi Zero 2 W. VibeMach is a hobby operating system with its own kernel and desktop, not a Linux distribution.

## Highlights

- **VibeBIOS modularization**: QEMU and Pi now expose versioned hardware operation tables with magic/size/target validation; driver modules for platform, network, storage, audio, display, input and entropy are separated from the common kernel. Pi builds relocatable ARM64 objects and `check-pi-bios.sh` verifies no direct driver calls or unresolved symbols.
- **TCP and transport**: RX window/ring increased 4→16 KiB per connection (64 slots), MSS negotiated up to 1200 bytes with 536 fallback, POSIX TCP reads up to 4096 bytes, MSG_PEEK/EOF preserved. QEMU keeps the instrumented host relay with end-to-end TLS verification; relay is not included in the Pi image.
- **VibeWeb CPU/JS/network speed**: parallel external script transfers in document order, batched DOM/geometry sync to LibJS, compact CSS property sync, single-pass RGBA resize, viewport-priority image queue, CURL handle reuse, progressive preview capped to 192 KiB, and litehtml profile logs disabled unless `--timing`.
- **CSS and navigation robustness**: 15 s cumulative CSS wait budget, sliding CSS discovery window, CSS-before-JS priority, one temporary transport retry, rejection of 404/206/HTML/JSON/oversized CSS, and one retry for temporary document GET failures with 8 s first connect / 15 s retry / shared 30 s budget. Certificate and hostname verification remain enabled.
- **Bounded public-resource RAM cache**: 3 MiB LRU cache (128 entries, 512 KiB/entry, 300 s TTL) for public HTTPS images and scripts, respecting Cache-Control public/max-age, Age/Date, cookies, redirects and known Vary rules; cleared on refresh and under memory pressure.
- **Existing 0.6 features**: native 1080p browser surface without maximize blur, progressive plain/gzip loading with streaming decoder, aligned click hit-testing, native calculator, responsive desktop, Display resolution/FPS settings, V3D TMU presentation blit, PM watchdog power controls, HID mouse Report Protocol wheel/wide-axis support, VibeTerm, dynamic Notepad, Unix tools and VibeAgent.

## Assets

- **VibeMach-QEMU-0.6.1.zip** — VibeBIOS QEMU kernel, clean EXT4 template with current VibeWeb ELF, launcher, relay/bridge and instructions.
- **VibeMach-QEMU-0.6.1-Browser.img.xz** — clean 128 MiB EXT4 browser image for QEMU.
- **VibeMach-Raspberry-Pi-Zero-2-W-0.6.1-Browser-VibeAgent-Terminal-Notepad.img.xz** — complete 256 MiB microSD image with modular Pi VibeBIOS drivers and rebuilt browser.
- **VibeMach-0.6.1-Source.zip** — complete updated source, tests, scripts, ARM64 runtime libraries and sanitized VibeAgent.
- **SHA256SUMS.txt** — verify downloads with `sha256sum -c SHA256SUMS.txt`.

## Validation and limits

Host full regression suite PASS; QEMU NetSpeed benchmark with new kernel + rebuilt browser PASS (1 MiB local HTTP 886→348 ms; JS order PASS); clean QEMU bundle boot and checksum verification PASS; Pi image acceptance in QEMU `raspi3ap` PASS; Pi VibeBIOS symbol/module audit PASS. Physical Pi Wi-Fi/DHCP, V3D/HDMI audio and external website performance remain hardware-side checks. These are controlled synthetic measurements, not guarantees for real websites or radio speed. Web compatibility remains partial; WebP is unsupported; V3D page-layer compositing remains CPU-rendered. This is an experimental release; do not use untrusted pages or binaries.
