# VibeOS SSH v0.1 - development preview

Baseline: VibeOS.zip with TCP server stage 1, userspace API stage 2, hardware RNG stage 3C.1, and KEX stage 3C.2. Extract into the root of that project (back up the working tree first). Wi-Fi, USB, net.c and net.h are unchanged. The package includes the required Monocypher 4.0.2 source files and license.

## Build and install

```
make clean
make TARGET=pi -j$(nproc)
make -B -f Makefile -f user/ssh/sshd.mk TARGET=pi vibeos_root/bin/sshd
```

Copy `build/kernel8.img` to the boot partition, `vibeos_root/bin/sshd` to the VibeOS `/bin` directory, and your PC's `~/.ssh/id_ed25519.pub` to the VibeOS root named `ssh_authorized_keys` (no extension). Copy ONLY the public key. The server requires KAPI version 3 (new kernel), one standard `ssh-ed25519` public key line, and an IP address. Stop the old sshprobe before starting sshd. On VibeOS run `sshd`. It creates `/sshfiles` and a 32-byte `/ssh_host_seed.bin` on first startup and prints the host key fingerprint. Do not copy or disclose the host seed. FAT32 provides no permissions or private storage; physical and local application access must be trusted.

On PC, use a separate known_hosts file, compare the displayed fingerprint with the one on the Pi, and confirm only if they match:

```
ssh -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 root@192.0.2.10
```

Test `help`, `pwd`, `ls`, `tcc -v`, `exit`. For remote execution pass a single command and use absolute VibeOS file paths. No pipes, redirection, shell expansions, nested process creation or full interactive child terminal. Child console output is captured (up to 32 KiB) and returned on completion; stdin is EOF. Native commands use the OS's current global cwd, which is not changed by the SSH service. `/sshfiles` shown by the SSH prompt/pwd is the staging directory, not a POSIX per-process cwd. Commands and native binaries run with the privileges of VibeOS; this is NOT a security sandbox.

```
scp -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 hello.c root@192.0.2.10:/sshfiles/hello.c
ssh -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 root@192.0.2.10 'tcc /sshfiles/hello.c -o /sshfiles/hello'
ssh -o UserKnownHostsFile=~/.ssh/known_hosts_vibeos -o IdentitiesOnly=yes -i ~/.ssh/id_ed25519 root@192.0.2.10 '/sshfiles/hello'
```

The modern scp client uses SFTP. Do not use scp -O (legacy SCP). SFTP v3 supports flat staging directory listing, stat, basic file download/upload, four handles, sequential uploads up to 4 MiB per file, with writes buffered until CLOSE. Directory creation, file removal/rename, metadata updates, nested directories, symlinks, resuming transfers, and direct boot file updates are not supported. An interrupted or failed write must be retested; FAT32 commit is not power-loss atomic. `/` in SFTP is an alias for the staging directory, not the boot partition. Native commands are trusted and not confined by the SFTP path filter.

## Protocol / limitations

- One authenticated root session/channel at a time; X25519, Ed25519 host signature, SHA-256, OpenSSH ChaCha20-Poly1305. No password authentication or forwarding. An unsigned key query is never considered authentication; the signed request is verified against the authorized public key and session ID.
- No rekey; closes if client requests rekey or at conservative traffic/sequence limits. Idle timeout approximately 5 minutes after encryption. Short-term LAN testing only. No strict KEX extension, multi-channel sessions, automatic startup or full OpenSSH feature parity.
- Existing TCP implementation has not been validated for retransmission, flow control under loss, or large transfers. Start with small files; no OTA update. Hardware RNG was functionally tested previously, not independently validated for entropy quality or concurrent use. Existing native process scheduler and FAT32 are not security-isolated. Do not expose port 22 to the Internet or untrusted networks.
- `q` stops service locally when it is not blocked waiting for a native command. Do not kill sshd while a native child is running; callback lifetime depends on the existing process manager.

## Verification

ARM64 Cortex-A53: sshd and Monocypher compiled and linked as PIE with Clang/LLD, modified process.c and kapi.c compiled individually against stage 1 TCP headers. Full kernel build with GCC and hardware integration not performed in this environment.

Native Linux harness, simulated KAPI with POSIX sockets/files and mock execution, independent Python cryptography client: valid X25519/Ed25519 handshake, NEWKEYS and authenticated encrypted packet exchange, unknown key rejection, invalid signature rejection, altered tag rejection, authenticated exec/exit status (stub), minimal interactive shell, 32 KiB fragmented SFTP upload/download byte-for-byte, path traversal rejection, reconnect and host key persistence across restart: PASS. The host harness is not a test of the Pi scheduler, TCC, FAT32 or actual TCP stack. Actual OpenSSH 10.0 interoperability for this complete stage remains to be tested. No external security audit.

Protocol references: RFC 4252 (authentication), RFC 4253 (transport), RFC 4254 (channels), RFC 8731 (Curve25519), OpenSSH PROTOCOL.chacha20poly1305, SFTP v3 draft. Monocypher license and authors are included in vendor/monocypher.
