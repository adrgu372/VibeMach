VibeMach QEMU / ARM64 / 1920x1080
Native kernel 0.16.0 + KDE-inspired desktop 0.3.

Install qemu-system-arm qemu-system-gui python3 on Debian/Ubuntu/Mint.
Run: bash run.sh
At vm> enter: run /disk/bin/desktop
Escape exits desktop; exit shuts down. Ctrl+Alt+G releases the mouse.
This package has a ready EXT4 disk with the desktop ELF preinstalled. It is
persistent; keep a pristine backup. Verify SHA256SUMS before first use only,
because disk.ext4 changes after you use the OS. Network is QEMU VirtIO Ethernet,
not physical Wi-Fi. Test link uses a loopback-only UDP endpoint.

Source and GPL-3.0 project license: https://github.com/adrgu372/VibeMach
Independent dependencies retain their original terms. See NOTICE.md.
Host tests and ELF byte-for-byte readback passed; this packaged image has not
been booted in the packaging environment. See repository docs/VALIDATION.md.
