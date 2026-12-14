VibePi Desktop 0.2 -- Zero 2 W, BCM43430 rev 2 / 43436
EXPERIMENTAL HARDWARE INTEGRATION. Use the existing spare VIBEPI card and back up your documents first.

Install on Linux (not on Pi):
  ssh-keygen -t ed25519 -f ~/.ssh/vibepi_ed25519
  bash VibePiDesktop/install-sd.sh /media/$USER/VIBEPI ~/.ssh/vibepi_ed25519.pub
Skip ssh-keygen if the key already exists. The installer does not format the card. It downloads firmware/NVRAM/CLM from the Raspberry Pi distro firmware repository; a trusted local directory with the three brcmfmac43436-sdio files may be specified via VIBE_FW_DIR. Firmware downloads were not executable in the build environment. The previous kernel and known-good 0.1.4 are retained on the card. No client private key is copied. The SSH server host seed is generated on the PC and retained on the card; protect physical access to it.

After boot, desktop should start automatically at 1280x720. Network tray -> Initialize -> Scan -> choose SSID -> enter WPA2-PSK password -> Connect. Wait for an IPv4 address. Test with 2.4 GHz WPA2-Personal (not WPA3/enterprise). Start SSH explicitly. Open Terminal and type ssh-fingerprint to compare with the client fingerprint; from PC ssh -i ~/.ssh/vibepi_ed25519 root@<IP>. Remote commands: help, status, uptime, ip, usb, storage, ssh-fingerprint, exit. Single diagnostic session, no arbitrary program execution, SFTP or password login. Unreviewed prototype: use only on a trusted isolated LAN, never expose port 22 externally. Stop SSH when done. DHCP lease expiry is handled, renewal not implemented. Password is not saved by this desktop. Wireless operations can temporarily pause the interface.

Notes/Files use the card's VIBEDATA directory via SDHOST/FAT32; 8 KiB ASCII .txt editor. No journaling. Save only disposable data until verified. The desktop starts even when storage mount fails; persistence and firmware loading then unavailable. Local Terminal is a diagnostic command UI, not a process shell. Escape returns to console if no unsaved changes; desktop command reopens it. Hold Space or Esc during initial USB input polling to attempt recovery console. To revert with card mounted on Linux:
  cp /media/$USER/VIBEPI/vibepi8-0.1.4.bak /media/$USER/VIBEPI/vibepi8.img
  sync

This is the single-core bare-metal Pi runtime from 0.1.4, not full VibeMach with VM/SMP/ELF isolation. The KDE-style compositor is adapted from desktop3.c and the tested QEMU desktop. It is CPU-rendered, with dirty rectangles, not GPU accelerated. Prior V3D diagnostics retained (gpu command). USB reconnect issue remains open. SSH code/crypto and TCP/FAT/SDHOST are adapted from the user's VibeOS(1).zip; ssh/sshd-original.c retains original for reference. Firmware and actual SDHOST/WiFi/SSH/desktop integration are not hardware-tested. No claim of working OpenSSH interoperability.

Build: bash build.sh (clang, lld, llvm-objcopy). See TEST-RESULTS.txt for actual local checks.
