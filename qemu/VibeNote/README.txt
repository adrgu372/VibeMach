VibeNote 0.1 - native Notepad for VibeMach Native 0.16.0 (ARM64 QEMU)
=====================================================================

INSTALL AND RUN
---------------
1. Stop the old QEMU instance using the guest shell's exit command.
2. Extract VibeNote-0.1-VibeMach-0.16.0.zip inside the existing 0.16.0
   release directory. You should have VERSION, prebuilt/, native/, sdk/
   and VibeNote/ in the same directory.
3. Run: bash VibeNote/run-notepad.sh
4. At the guest vm> prompt, run: run /disk/bin/notepad
5. Click the graphical QEMU window and type. Ctrl+S or F2 saves. Esc
   returns to the serial shell (the last displayed frame may remain).
6. At vm>, use: cat /disk/notepad.txt
7. To test persistence, exit the guest, rerun the same host script, and
   launch the editor again. The same note should open.

The script installs the precompiled static ARM64 ELF into /bin/notepad
on a separate EXT4 image called notepad-test.ext4. In the guest its path
is /disk/bin/notepad. It keeps this image across runs, copies the original
fixture only once, and never modifies prebuilt/v0.16.0/disk.ext4 or
manual-test.ext4. Installation verifies the ELF bytes with debugfs and
uses read-only e2fsck before and after modifying a staged copy.
No kernel rebuild is required. QEMU and e2fsprogs (debugfs/e2fsck) are
required on the Linux host. The original kernel.img remains untouched.

EDITOR CONTROLS
---------------
- Ordinary US ASCII keyboard mapping, Shift, Caps Lock, key repeats.
- Enter creates a line; Tab inserts spaces; Backspace and Delete edit.
- Arrows, Home, End, Ctrl+Home/End, Page Up/Down navigate.
- Shift+navigation or mouse drag selects text; Ctrl+A selects all.
- Mouse click places the caret; mouse wheel scrolls; Save button works.
- Ctrl+S or F2 saves. Esc or Ctrl+Q closes. Unsaved changes require a
  second close request to discard; save first if you want to keep them.
- Default file: /disk/notepad.txt. For another file, use e.g.
  run /disk/bin/notepad /disk/my-note.txt

LIMITATIONS
-----------
This is an original native equivalent of a Notepad, not a port of the
proprietary Windows Notepad binary. The existing display ABI grants one
exclusive owner at a time: quit desktop-demo first. VibeNote paints its
own screen with the original VibeSDK/libvibeui and uses real raw VirtIO
input calls. It does not run as a window inside desktop-demo yet.
Documents are limited to 8192 bytes and ASCII with LF line endings
(existing tabs are preserved). No Unicode/diacritics, clipboard, undo,
file-picker or OS keyboard layout service yet. US key mapping is explicit.
Existing non-ASCII, CRLF, binary, non-regular or oversized files are
rejected, not silently truncated. The final save target must be a regular
file or a new file under /disk. Saves use the native journaled create or
exact replacement operations already used by the VibeMach shell.

BUILD AND HOST TESTS
--------------------
From the original release root, using the shipped SDK:
  bash sdk/build-app.sh VibeNote/notepad.c VibeNote/notepad.elf
  bash VibeNote/test-host.sh
If rebuilding the ELF, regenerate SHA256SUMS in VibeNote/ before running
run-notepad.sh. The packaged binary is already compiled and checksummed.
The included tests exercise the ORIGINAL kernel ELF loader, editing model,
keyboard event sequences, the SDK renderer, save/reopen/replace and close
logic with host-side mocked native syscalls. See TEST-RESULTS.txt.
The packaging environment lacked qemu-system-aarch64 and debugfs/e2fsck;
real guest keyboard, display and EXT4 integration still need your QEMU
run. Host simulations are not a claim that the real guest tests passed.
