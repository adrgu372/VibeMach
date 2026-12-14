# Checkpoint validation — 2026-12-14

## Observed on the project's Linux PC and physical Raspberry Pi

- QEMU Native 0.16.0: `[ALL] PASS VibeMach 0.16.0 QEMU + Linux filesystem checks`; interactive shell, EXT4 create/write/append/links/rename and persistence after reboot.
- QEMU desktop: graphical mouse/input, persistent editor, Full HD rendering and the partial-transfer optimization reported working by the project owner. The KDE-style overlay is included.
- Pi Zero 2 W: bare-metal boot, HDMI 1920x1080, USB HID, MMU/cache, mounted FAT32, BCM43430 rev 2 / BCM43436 SDIO and radio firmware, scan, WPA2 association, DHCP, TCP/IP, SSH key-only session with `help`, `status`, `uptime`, `ip`, `usb`, `storage`, `perf` and `ssh-fingerprint`.
- Pi hardware GPU diagnostic: clear, QPU triangles and binning passed earlier on hardware. The current compositor is CPU-rendered; V3D self-test is a separate command.
- Boot video: desktop visible approximately 6.65 seconds from the start of recording; approximately 2.45 seconds from the first visible kernel messages. The exact electrical power-on moment was not established.
- Known issues: drag responsiveness, occasional USB reconnects, expensive synchronous input/network peaks; no full Pi SMP/VM integration or accelerated compositor. SSH is limited to read-only diagnostics.

## Repackaging / rebranding checks

The project/desktop name was updated to VibeMach and the Pi status label to 0.2.2. The historical on-card filename, SSH wire protocol identifier and `vibepi$` prompt are retained for compatibility. `branding.patch` records the small visible-label changes.

- QEMU ARM64 desktop and kernel rebuilt successfully. Kernel binary is byte-identical to the previous KDE overlay's kernel. Host desktop/WM/PTY/network and partial-GPU transfer tests passed. The QEMU release's EXT4 image was modified using libext2fs, and the desktop ELF was reopened and compared byte-for-byte. The packaged QEMU image itself was not booted in this environment; QEMU/e2fsck executables were unavailable here.
- Pi ARM64 image rebuilt successfully. Host compositor tests at 1920x1080 and 1280x720, DHCP, VC4 packet construction, fast-console scroll and RNG mock tests passed. The rebuilt branded Pi image was not run on physical hardware here. The exact prior 0.2.2 RNG-fixed hardware-tested boot image is included separately.
- The SD builder requires the external board/radio firmware and host `mtools`/`dosfstools`. Network downloads and these tools were unavailable in the packaging environment; a complete firmware-containing SD disk could not be generated here. The included script constructs it locally and checks each file and FAT32 before assembling an MBR disk. No claim of an independently boot-tested fresh SD image.
- Historical source docs and old test-result files describe their original checkpoints; this page is the current evidence summary.

## Reproducing the exact prior naming

Reverse `docs/branding.patch` from the repository root with `patch -R -p1 < docs/branding.patch` in a disposable copy. The exact previous Pi boot image is also retained without modification.
