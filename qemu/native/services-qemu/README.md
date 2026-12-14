# VibeMach Native QEMU target

Current version is recorded in the root VERSION file. The source and test
history is in the root CHANGELOG.md and STATUS.md.

Run from a fresh extraction on Linux:

```
bash native/services-qemu/run-prebuilt.sh
# Or build and run the complete suite using the GNU cross-toolchain:
make TARGET=qemu test-all
```

The experimental write profile uses disposable 16 MiB EXT4 images, not physical
storage. 0.14.4 supports 256 KiB regular-file mutations and a single external
extent leaf. The prebuilt suite exercises QEMU BIO, cancellation, lifecycle,
file descriptors, sparse trees, reboot persistence, Linux filesystem checks and
12 CPU/RAM configurations. The source build additionally runs host regressions.
0.14.4.1 passed the full user QEMU suite. 0.14.5 adds bounded multi-group
allocation and replay. Run `--multi` for the focused two-group test or `--file`
for the descriptor fixture before repeating the complete suite. The two-group
source fixture requires libext2fs-dev. v0.14.5 passed the user QEMU suite.
0.14.6 adds journaled range writes, 64-bit offsets and sparse size/copy/truncate.
The 256 KiB limit now bounds a transaction or legacy create/put payload, not
a regular file. Run --file for the new streamed and high-offset fixtures.
The user confirmed v0.14.6 QEMU/e2fsck PASS.
0.14.7 adds multiple GDT blocks, scalable geometry, mutable multi-level
extent trees and regular hard links. Run --file and --wide for focused tests.
Host and library verification passed; guest validation is pending.
