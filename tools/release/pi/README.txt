VibeMach 0.2.2 / Raspberry Pi Zero 2 W / 1920x1080

The boot/*.img files are ARM64 boot payloads, NOT complete SD disks.
- boot/vibepi8.img: newly compiled VibeMach-branded build.
- boot/vibepi8-tested.img: exact 0.2.2 RNG-fixed prior image tested on hardware.
- boot/vibepi8-safe.img: previous Full HD fallback without experimental MMU.

Fresh SD on Linux:
  sudo apt install curl dosfstools mtools python3
  bash build-sd.sh
  # alternatively: bash build-sd.sh --tested
The result VibeMach-Zero2W-SD.img is a 129 MiB MBR/FAT32 disk with the selected
kernel and downloaded upstream Raspberry Pi and BCM43436 firmware. No physical
disk is written by the builder. Use GNOME Disks / Raspberry Pi Imager to write
it to a spare SD. This erases that SD. The firmware remains under its separate
upstream license; it is not included in this downloadable GPL release.
Optional: VIBE_BOOT_FW_DIR and VIBE_WIFI_FW_DIR point to trusted local board
firmware and radio firmware directories (only whitelisted files are copied).

Existing working card (with Full HD config and firmware already installed):
  bash update-card.sh /media/$USER/VIBEPI
  # known-good prior image: bash update-card.sh /media/$USER/VIBEPI --tested
The updater preserves previous kernel, configuration, files and SSH identity.

SSH (optional, local trusted isolated LAN only):
  test -f ~/.ssh/vibepi_ed25519.pub || ssh-keygen -t ed25519 -f ~/.ssh/vibepi_ed25519
  bash provision-ssh.sh /media/$USER/VIBEPI ~/.ssh/vibepi_ed25519.pub
After boot, Network Manager: Initialize, Scan, connect to a 2.4 GHz WPA2 network.
Start SSH and obtain ssh-fingerprint in the local terminal. Verify it against
the client's host fingerprint before connecting. From your PC:
  ssh -i ~/.ssh/vibepi_ed25519 root@<IP>
No shared host seed, Wi-Fi password or client key is supplied. SSH is an
experimental key-only read-only diagnostic shell; never expose to the Internet.

Pi uses its own single-core bare-metal runtime, separate from the QEMU SMP
kernel. CPU compositor, independent V3D self-test. See repository docs for
current testing evidence and limitations. The rebranded binary was compiled and
host-tested, not independently booted on a Pi in the packaging environment.
The exact tested binary is included as fallback. The full SD builder requires
external downloads and has not been run end-to-end in this environment.

Source: https://github.com/adrgu372/VibeMach
License: GPL-3.0-only for project code; third-party notices retained.
