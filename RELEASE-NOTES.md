# VibeMach 0.6 — QEMU & Raspberry Pi Zero 2 W

A cumulative native ARM64 release for QEMU and Raspberry Pi Zero 2 W. VibeMach is a hobby operating system with its own kernel and desktop, not a Linux distribution.

## Highlights

- **VibeWeb clarity and performance**: shared browser surface extended to native 1920x1080; maximizing or resizing renders page text and images at real pixel resolution instead of upscaling a 1280x720 bitmap. Default window remains 1280x720. Progressive HTML previews render while the response downloads, with a streaming gzip/deflate decoder, progress shown in the toolbar, two parallel image workers, and nonblocking preview parsing (external CSS/images finish after the final document). Fixed click hit-testing for links containing child elements under JavaScript.
- **VibeDesktop responsive layout**: Display settings for resolution and FPS persisted in `/disk/.desktop.cfg`; native-resolution Pi rendering; windows and desktop applications fit the selected resolution; launcher, dock, Settings, Network, Store, Notes and VibeWeb toolbar use adaptive geometry with aligned hit boxes.
- **Native VibeCalc**: calculator state remains in its isolated process over the shared surface, while VibeDesktop renders the interface natively with sharp desktop text and buttons at any window size.
- **Raspberry Pi hardware**: V3D TMU scale blit for native-resolution presentation with CPU fallback; mailbox double-buffered framebuffer; PM watchdog restart/shutdown; USB HID mouse switched to Report Protocol with HID descriptor parsing for wheel, report IDs and 12/16-bit axes; wide-axis normalization preserves small movements. Wi-Fi/DHCP/DNS, HDMI audio, hardware RNG and the 0.4.8 SD/EXT4 driver tree remain included.
- **VibeWeb browser features carried forward**: litehtml + libcurl/OpenSSL HTTPS, PNG/JPEG/GIF/BMP/SVG subset, gradients, opacity/masks/compositing, LibJS bridge with SPA history/selectors/Web APIs/fetch/XHR, forms, links, back/forward/reload and resizable desktop window mode.
- **VibeTerm / Notepad / Unix tools / VibeAgent**: full PTY terminal with job control and ANSI/VT100; dynamic UTF-8 editor up to 4 MiB with syntax highlighting; `/bin/vibeutils` coreutils and VibePkg PATH aliases; VibeAgent 0.1.0 source and VPKG.

## Assets

- **VibeMach-QEMU-0.6.zip** — runnable QEMU bundle with developer-full kernel and browser-ready disk, VibeWeb browser/native binaries, fixtures, VibeAgent source/package, launchers and tests.
- **VibeMach-QEMU-0.6-Browser.img.xz** — complete EXT4 QEMU disk image with VibeWeb installed as a desktop app, `/start.html` and `/ca.pem`; pair with `kernel.img`.
- **VibeMach-Raspberry-Pi-Zero-2-W-0.6-Browser-VibeAgent-Terminal-Notepad.img.xz** — complete bootable 256 MiB microSD image. Flash with Raspberry Pi Imager "Use custom" on a spare card.
- **VibeMach-0.6-Source.zip** — cumulative source, build scripts, tests, vendor notices and sanitized VibeAgent source.
- **SHA256SUMS.txt** — verify assets with `sha256sum -c SHA256SUMS.txt`.

## Validation

- Host desktop/resolution tests: PASS for 1920x1080, 1280x720, 1024x768 and 640x480 (launcher, dock, app controls, fit, incremental/full pixel identity).
- Full browser host suite: PASS, including click regressions, LibJS bridge, HTTP, images and compositing.
- QEMU click regression and JavaScript child-link click: PASS.
- QEMU slow-response progressive loading: PASS for plain and gzip responses (early preview before download completion).
- QEMU VibeWeb desktop window test: PASS — Start-menu launch, keyboard forwarding, maximize/full-window paint, titlebar close and desktop repaint.
- HID mouse packet tests: PASS for wheel byte, Report Protocol descriptor layouts, report IDs, 16-bit/12-bit axes and multi-report selection.

## Limits

V3D currently covers offscreen clear/triangle probes, background tiles, TMU scale blit and display presentation; page-layer compositing remains CPU-rendered. WebP decoding is not implemented. LibWeb/LibJS remains a partial port, not general web compatibility. Physical Pi Wi-Fi/DHCP, V3D and HDMI audio remain hardware-side checks. This is an experimental release; do not use untrusted pages or untrusted binaries.
