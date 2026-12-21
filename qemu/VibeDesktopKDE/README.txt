VibeMach QEMU shared-kernel Full HD preview.
The desktop is linked as /bin/desktop in InitRAMFS, and the terminal worker
spawns /bin/desktop rather than requiring an ELF installed on /disk.
The old overlay patch is retained for history only; do not apply it to this tree.
Use the package's top-level run-qemu.py. Run desktop at vm>.
Build the shared kernel with make TARGET=qemu all (GNU) or the LLVM command
in the top-level README. Host tests use the current shared kernel GPU headers.

0.3.5: persistent optional pins, running-only taskbar, tray notifications, inline address edit, clean launch, native Y4M preview (video-only) and separate WAV playback. See distribution README for limits and import instructions.
