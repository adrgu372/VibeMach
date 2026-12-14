VibeOS SSH v0.2 - headless development update
============================================
Requires the working VibeOS SSH v0.1 installation (KAPI v3, TCP server,
Monocypher in vendor/monocypher and user/ssh/sshd.mk). This ZIP is an
incremental source update, not a complete OS image. Preserve your existing
Monocypher declaration correction and your previous working kernel/sshd.

Files changed:
  kernel/shell.c    boot.cfg ssh=on handling; one boot service owns WiFi
  user/bin/sshd.c   --auto, WiFi configuration/retry, PTY CRLF, SFTP fixes
No WiFi, USB, TCP driver or KAPI layout changes.

Install on Linux from your existing VibeOS source directory:
  unzip -o ~/Downloads/VibeOS-SSH-v0.2.zip -d .
  make clean
  make TARGET=pi -j$(nproc) && \
    make -B -f Makefile -f user/ssh/sshd.mk TARGET=pi vibeos_root/bin/sshd

Back up the working SD card kernel8.img and bin/sshd before replacing them.
Copy build/kernel8.img to /kernel8.img and vibeos_root/bin/sshd to /bin/sshd.
Keep /ssh_authorized_keys and /ssh_host_seed.bin (never share the seed).
Do not add a second copy of sshd.c to kernel/.

On the SD card, edit /etc/wifi.conf:
  ssid=YOUR_SSID
  pass=YOUR_WIFI_PASSWORD
No quotes. For an open network, pass= is empty. WPA2-PSK supported by the
existing driver. The password is stored as plaintext; keep the card secure.

Edit /etc/boot.cfg, preserving existing splash and boot settings. Set exactly:
  wifi=on
  ssh=on
Both must be enabled. ssh=off restores previous one-shot wifi=on behavior.
On boot, the shell starts /bin/sshd --auto instead of a separate wifi auto
process. The daemon requires successful association and DHCP before listening.
On link loss or changed IP it closes the connection/listener and retries after
10 seconds (plus any driver timeouts). Status is checked roughly every 5 s.
Automatic mode logs to UART if available and does not read local keyboard.
Do not start a second sshd or use manual wifi connect/disconnect in auto mode.
Disable ssh=on in boot.cfg and restart to restore manual control.

Test after boot, using the IP shown in your router (reserve DHCP if desired):
  ssh -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos \
      -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 root@192.0.2.10
Retain host key checking. No host key change is expected if the seed is retained.
Test help, pwd, ls, tcc -v; exit. Test SCP using a small file:
  printf 'hello VibeOS\n' > test.txt
  scp -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos \
      -i ~/.ssh/id_ed25519 test.txt root@192.0.2.10:/sshfiles/test.txt
  scp -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos \
      -i ~/.ssh/id_ed25519 root@192.0.2.10:/sshfiles/test.txt received.txt
  cmp test.txt received.txt
Also overwrite with a shorter file and compare again. Disable the access point
briefly and restore it; test a fresh connection after DHCP comes back.

SFTP accepts WRITE|CREAT without TRUNC (preserves existing tail unless client
sets final length), implements size-only FSETSTAT, and sends exit status on EOF.
POSIX metadata updates, append/resume, subdirectories and rekey are not supported.
Upload limit remains 4 MiB per file. PTY native output normalizes LF to CRLF;
non-PTY command output and binary SFTP remain unmodified. One session at a time.

Validation performed: Clang/LLD ARM64 Cortex-A53 userspace compile/link, shell.c
cross-compile, local independent client tests (auth, signature rejection,
tamper rejection, 32 KiB upload/download, path checks, flags 10, shorter
file/FSETSTAT, tail preservation, new file, SFTP EOF, PTY CRLF, persistent host
key), simulated initial WiFi failure and link drop with stale IP, successful
retry and no keyboard polling. Hardware/whole kernel build/OpenSSH SCP client
not tested in this environment. No security audit. LAN development only.
Kernel image OTA, remote reboot, safe self-update/rollback and full shell cwd
support are deferred. Do not remotely overwrite the active boot image until
recovery and large transfer tests have been completed.
