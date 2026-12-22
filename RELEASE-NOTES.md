# VibeMach 0.5.9 — QEMU & Raspberry Pi Zero 2 W

A cumulative native ARM64 release for QEMU and Raspberry Pi Zero 2 W. VibeMach is a hobby operating system with its own kernel and desktop, not a Linux distribution.

## Highlights

- **VibeWeb**: native litehtml browser with libcurl/OpenSSL HTTPS (certificate and hostname verification in the tested CA/mismatch paths), PNG/JPEG/GIF/BMP and SVG subset, gradients, opacity/masks/compositing, forms, links, back/forward/reload, and a LibJS bridge over the litehtml DOM. It is now a normal desktop window in the Start menu, with title bar minimize/maximize/close controls, resizing and moving. The isolated browser process renders through a shared framebuffer; surface setup is incremental so the desktop paints the window immediately and stays responsive during startup. Esc or Close closes the window. Existing local LibWeb/LibJS pages remain available.
- **VibeTerm**: full PTY terminal in the desktop with session and foreground process groups, stdin/stdout/stderr inheritance, job control, ANSI/VT100 colors/cursor/alternate screen/scrollback, resize, UTF-8 and terminal replies. Interactive `dash -i` works in the Pi image desktop terminal after PTY session inheritance was corrected; Nano and VibeAgent work in the same terminal.
- **Notepad / VibeStudio**: removed the 8 KiB per-file limit; heap-backed dynamic buffers up to 4 MiB, efficient load/save, full UTF-8 editing and diacritics, and syntax highlighting for C/C++, Shell, Makefile and JSON.
- **Unix coreutils**: `/bin/vibeutils` multi-call applets expose common commands in PATH; shell PATH resolution finds active VibePkg executables in `/disk/apps/NAME/active/...` and version directories, and the kernel installs `/bin/NAME` aliases at boot.
- **VibeAgent 0.1.0**: native agent CLI source and VPKG included, with HTTPS verification, tool calls and Dash command execution.
- **Raspberry Pi Zero 2 W**: complete 256 MiB SD image built from the 0.4.8 hardware driver tree with SDHOST read/write, EXT4/JBD2, mailbox framebuffer 1920×1080 page-flip/damage, HDMI console, USB HID, built-in CYW43 firmware/NVRAM/CLM, Wi-Fi/DHCP/DNS, hardware RNG, HDMI audio and V3D probe.

## Assets

- **VibeMach-QEMU-0.5.9.zip** — runnable QEMU bundle: `developer-full` kernel and disks (including `browser-ready.ext4`), launchers, VibeWeb browser/native binaries, fixtures, VibeAgent source/package and tests.
- **VibeMach-QEMU-0.5.9-Browser.img.xz** — complete EXT4 QEMU disk image with VibeWeb installed as a desktop app, `/start.html` and `/ca.pem`; pair with `kernel.img` in the QEMU bundle.
- **VibeMach-Raspberry-Pi-Zero-2-W-0.5.9-Browser-VibeAgent-Terminal-Notepad.img.xz** — complete bootable microSD image (256 MiB uncompressed). Flash with Raspberry Pi Imager "Use custom" on a spare card.
- **VibeMach-0.5.9-Source.zip** — cumulative source, build scripts, tests, vendor notices and sanitized VibeAgent source.
- **SHA256SUMS.txt** — verify assets with `sha256sum -c SHA256SUMS.txt`.

## Validation

- Host desktop/VT terminal tests: PASS, including interactive PTY ANSI/cursor/alternate-screen/UTF-8 scrollback, keys and clean exit; dynamic >8 KiB Notepad UTF-8 edit/save/reload and syntax rows; 165 bounded presents/blits.
- Host PTY/termios and VibeUtils tests: PASS.
- QEMU developer suite (`test-qemu-developer.py --skip-self-rebuild`): PASS, including streaming VibePkg build/install/launch through PATH.
- QEMU Unix suite (`test-qemu-unix.py`): PASS, including Dash pipeline, GNU Make jobs, Nano save/readback and Ctrl-Z/jobs/bg/fg/Ctrl-C job control.
- Extracted QEMU bundle `test-qemu-unix.py` and VibeWeb HTTP link/back browser check: PASS.
- `test-qemu-browser-app.py`: PASS — Start-menu VibeWeb desktop window, start.html render, keyboard F5 forwarding, titlebar close and desktop repaint.
- QEMU launcher uses a fresh `data-browser-059-window.ext4` disk name so an older persistent disk with a pre-window `/vibeweb` binary cannot make the window close immediately on launch.
- Pi image desktop terminal, interactive Dash (`dash -i`) and the Start-menu VibeWeb desktop window (launch, stays open, Esc closes) were verified under QEMU `raspi3ap`.
- Raspberry Pi image `test-browser-image.py` (`raspi3ap`): PASS for default desktop, USB Ctrl+Alt+F1 console shortcut, interactive Dash input, Nano navigation/save/readback, chmod numeric/symbolic + EXT4 access checks, VibeAgent config/OpenSSL initialization with BCM2837 entropy, VibeWeb render and clean shutdown. Desktop terminal `dash -i` was also verified by QMP keyboard input and disk readback.

## Limits

V3D currently covers offscreen clear/triangle probes and background tiles; browser compositing remains CPU-rendered and the V3D 2D compositing stage is future work. WebP decoding is not implemented. LibWeb remains a partial port, not general web compatibility. This is an experimental release; do not use untrusted pages or untrusted binaries.
