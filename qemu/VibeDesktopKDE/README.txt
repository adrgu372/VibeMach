VibeDesktop 0.3 KDE-style / Full HD / Network Manager
For VibeMach Native 0.16.0, QEMU virt, ARM64.

Close the previous QEMU session cleanly. Extract this folder into the
existing VibeMach 0.16.0 root and run:
  bash VibeDesktopKDE/run-desktop.sh
At the vm> prompt:
  run /disk/bin/desktop

A separate persistent desktop-kde.ext4 is created from the latest prior
working disk (Fast, 1080p, desktop, Notepad, manual or original). Your old
disk and kernel are not changed. The launcher checks hashes and verifies the
new ELF on disk before boot. Later runs retain desktop-kde.ext4.

The 1920x1080 kernel is the same Fast build: partial VirtIO GPU transfers,
partial composition and bounded tile buffers. KDE-inspired taskbar,
application menu, system tray, right-aligned window controls and a native
clock. Notes, Files, Terminal (line-oriented PTY), Monitor are retained.
The original desktop3 compositor concepts are retained. The apps share the
compositor process except the terminal worker and its native shell.
Ctrl+F1..F5 launch Notes, Files, Terminal, Monitor, Network; Alt+Tab changes
focus, Ctrl+S/F2 saves Notes. Esc/Exit returns to the serial shell.
Ctrl+Alt+G releases QEMU mouse. Type exit in shell for a clean shutdown.
Notes still supports 8 KiB ASCII/LF.

NETWORK: open Network from the application menu or system tray. The
launcher adds the real VirtIO Ethernet device and QEMU user networking.
It also starts a loopback-only UDP echo endpoint at host port 40555;
Test link checks the guest's configured gateway with a matching UDP reply.
The result is a local link test, not Internet connectivity. No DHCP or DNS
client is added by this overlay. Wi-Fi UI has bounded scan/list, selection,
masked password, join/disconnect and status controls. wifi_abi.h is a
proposed ABI; the existing kernel DOES NOT implement it. In this build
Wi-Fi controls remain unavailable, no invented access points are shown.
Physical Wi-Fi driver integration into VibeMach is separate work.

HOST TESTS: bash VibeDesktopKDE/test-host.sh (original 0.16.0 SDK required).
Optional SANITIZE_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'.
Rebuild: bash VibeDesktopKDE/rebuild.sh (clang, ld.lld, llvm-objcopy, patch,
python3). Host tests simulate syscall and GPU responses. Actual QEMU boot,
network link test, keyboard/mouse and disk install not run in this container.
See TEST-RESULTS.txt. The companion VibePiBringup is not a Pi desktop build.
