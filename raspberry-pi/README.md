# Shared kernel on Raspberry Pi Zero 2 W

`make -C qemu TARGET=pi` builds `qemu/build/pi/kernel8.img` from the same
ARM64 kernel, trap bridge, regression worker and InitRAMFS as the QEMU
`virt` target. The Pi build uses the firmware spin table, BCM2836 local
timer and mailbox interrupts, and the PL011 serial console. It parks
after a clean shutdown. The separate Pi 0.2.2 desktop remains available
under `raspberry-pi/`.

`make -C qemu test-pi` runs the kernel on QEMU's Raspberry Pi 3B model.
It requires `dtc` and verifies timer and mailbox IRQs on every core, VM,
process lifecycle, IPC, a serial command and clean shutdown. The log is
`qemu/build/pi/boot-test.log`.

`make -C qemu test-pi-usb` sends shell commands through an emulated DWC2
USB keyboard, disconnects it and reconnects it. It repeats the same
sequence through a full-speed emulated USB hub. The Pi kernel runs
controller service on CPU0 outside the scheduler lock, handles USB
IRQ completions and feeds a bounded keyboard queue into the console.

`make -C qemu test-pi-sd` uses temporary FAT32 images produced by
`mkfs.fat` and mtools. It verifies SDHOST card geometry, a nested file read
across sectors and clusters, write refusal, rollback after a cyclic FAT
directory, and unchanged image hashes. The shared kernel mounts a
512-byte-sector FAT32 superfloppy or primary MBR FAT32 partition at
`/boot`, read-only, with short-name aliases inside the VFS node budget.

Previously Wi-Fi startup depended on FAT32 firmware reads. As of the
0.4.6 Pi image, the complete matched vendor firmware / NVRAM / CLM
set for BCM43436F is bundled in read-only kernel data (see
wifi-firmware/COPYRIGHT and README.txt). The firmware bytes are
unchanged and CLM upload and regulatory checks remain mandatory.
The physical image enables Wi-Fi with `vibemach.wifi=on`.
Use `sdio` / `wifi init` in the native shell to retry and `wifi scan`
for discovery. Use the Network application to join.
The top-level test-pi-wifi-init.py verifies startup without the FAT
firmware files, and test-pi-deferred.py checks first-frame ordering.
Physical association and DHCP cannot be verified in QEMU.

`make -C qemu test-pi-display` runs the userspace desktop demo against
the Pi firmware framebuffer. The test checks the image after a page flip,
moves the pointer using the emulated USB mouse, and sends Escape through
USB. Start it with `run /sbin/windowserver` from the shell. Its two isolated
clients publish shared surfaces over dedicated Mach ports. The compositor
uses the display ABI shared with VirtIO. Its drawing
is CPU-rendered. The Pi backend requests two scanout pages, checks firmware
responses, and tries the preferred EDID mode when available. Hardware
VSync and 1080p60 timing remain to be verified on a board.

The supplied `config.txt` describes the experimental Zero 2 W firmware
setup, with GPIO14/15 UART at 115200 baud and the DTB clear of the kernel's
static memory. Physical Zero 2 W boot is still pending.

## Driver provenance

Only the sources authorized for the Pi port are in this directory.

- **VideoCore IV:** `v3d/v3d.c`, `v3d_draw.h` and `v3d_cl.h` originate from
  `kernel/hal/pizero2w/` in VibeOS. The driver now accepts VibeMach platform
  bindings for mapped registers, bus translation, DMA cache maintenance,
  time, diagnostics and the mailbox request that powers the QPU.
  The Pi HAL provides those bindings. The opt-in `vibemach.v3d=on`
  kernel command-line option runs the hardware self-test on private
  offscreen surfaces. Triangle rendering and hardware compositing still
  need physical validation and integration with the window server.
- **Wi-Fi and USB:** `wifi-usb/` holds the driver sources selected from
  `VibeOS-WiFi-USB/vibeos-wifi-usb-sources.zip`. CYW43 has Pi GPIO,
  Arasan SDIO and read-only boot-volume firmware bindings. DWC2 and HID
  are linked through the
  shared kernel's Pi timer, DMA/cache, interrupt and console bindings.
  The SDHOST driver from the same archive supplies read-only sectors
  for the independent FAT32 reader and leaves the Arasan controller free.

The QEMU `virt` target builds no driver code from this directory. `make check-pi-v3d`
builds the driver object for Cortex-A53 and verifies packet layouts,
buffer lengths and tile addresses on the host. It does not initialize
the Pi or submit GPU work.
