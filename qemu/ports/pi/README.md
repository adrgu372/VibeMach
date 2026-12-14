# Raspberry Pi Zero 2 W driver sources

Only the sources authorized for the Pi port are in this directory.

- **VideoCore IV:** `v3d/v3d.c`, `v3d_draw.h` and `v3d_cl.h` originate from
  `kernel/hal/pizero2w/` in VibeOS. The driver now accepts VibeMach platform
  bindings for mapped registers, bus translation, DMA cache maintenance,
  time, diagnostics and the mailbox request that powers the QPU.
  The bindings remain to be implemented with the Pi HAL. The interface
  accepts bounded triangles and kernel pointers. The hardware probe is
  opt-in and uses a private offscreen surface. It must run once before
  exposing any drawing capability.
- **Wi-Fi and USB:** `wifi-usb/` holds the byte-for-byte driver sources
  selected from `VibeOS-WiFi-USB/vibeos-wifi-usb-sources.zip`. CYW43
  requires firmware and NVRAM data, a VibeMach SDIO/GPIO backend, firmware
  loading and a network interface. DWC2 and HID need VibeMach MMIO, DMA,
  IRQ, timer and input event adapters. The preserved source snapshot
  includes those drivers only.

The QEMU target builds no code from this directory. `make check-pi-v3d`
builds the driver object for Cortex-A53 and verifies packet layouts,
buffer lengths and tile addresses on the host. It does not initialize
the Pi or submit GPU work.
