VibePi Desktop 0.2.1 Fast Full HD - Raspberry Pi Zero 2 W

Upgrade on the Linux host (existing VIBEPI FAT card, Pi powered off):
  bash VibePiDesktop021/update-sd.sh /media/$USER/VIBEPI

This does not format the card or overwrite VIBEDATA, firmware or VIBESSH.
The current image and config are saved as vibepi8-0.2.bak and config-0.2.bak.
If the experimental EL2 MMU mapping fails, install the safe build:
  bash VibePiDesktop021/update-sd.sh /media/$USER/VIBEPI --safe
If there is no video or other unexpected behavior, restore the previous image/config:
  bash VibePiDesktop021/update-sd.sh /media/$USER/VIBEPI --rollback

The boot firmware is asked for 1080p60 CEA mode 16, no overscan, and the
kernel requests a native 1920x1080 framebuffer. Allocation falls back to
1280x720 if necessary. The desktop uses the actual returned framebuffer
width, height, pitch; the HDMI sink may still reject or scale a mode.

The fast build enables identity-mapped EL2 MMU with a private cached
compositor tile and readonly cached text. All other RAM, DMA and framebuffer
are normal noncacheable; peripheral registers are Device-nGnRnE. No general
VibeMach VM or SMP is introduced. Safe build uses the existing MMU-off path.
Both builds have split damage regions, bounded network polling, localized
monitor and taskbar updates, coalesced mouse movement, and a cached Wi-Fi UI
snapshot. Wi-Fi initialization, scan, and association remain synchronous.
The tested CYW43436 driver and existing card firmware/key files are retained.

VibeTerm commands:
  perf-reset   reset peak input/render/network duration counters
  perf         display actual framebuffer geometry, cache state, GPU status,
               last render/input/network times and peaks (microseconds)
  gpu-test     run the existing hardware V3D offscreen self-test (may take seconds)
  wifi-init    initialize existing Wi-Fi firmware (same as Initialize button)
  ip           current IPv4 address
  ssh-on       start experimental key-only LAN SSH
  ssh-fingerprint  show server key fingerprint

V3D self-test success does NOT mean GPU-accelerated compositing. Rendering
still runs on CPU0; this release optimizes CPU rendering and framebuffer
writes. Previous physical GPU validation does not validate this MMU build.
Neither 1080p scanout, MMU enable, Wi-Fi/SSH behavior nor real FPS has been
measured on a Pi in the build environment. See TEST-RESULTS.txt.

Build from source: PI_FAST_MMU=1 bash build.sh (or =0 for safe)
Host tests: bash test-host.sh
Original package source notes: README.txt (historical 0.2).
