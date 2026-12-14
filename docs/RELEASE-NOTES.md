# VibeMach 0.2.2 — first consolidated experimental checkpoint

Native ARM64 OS with a Full HD desktop and lightweight native applications. Separate QEMU 0.16.0 kernel and Raspberry Pi Zero 2 W runtime.

## Downloads

- `VibeMach-QEMU-0.16.0.zip`: native kernel image and persistent EXT4 disk, desktop preinstalled, launcher.
- `VibeMach-QEMU-core-0.16.0.zip`: original full QEMU regression release with prebuilt test images.
- `VibeMach-RPi-Zero2W-0.2.2.zip`: Pi native boot binaries, existing-card updater, local SD-image builder and SSH key provisioning.
- `VibeMach-RPi-0.2.2.img`: newly compiled branded native boot payload (not a raw SD disk).
- `VibeMach-RPi-0.2.2-tested.img`: exact prior image that the project owner used successfully on physical hardware.
- `SHA256SUMS`: release checksums.

The local SD builder downloads the separate upstream board and radio firmware. No shared SSH host seed or wireless credential is shipped. Upstream and vendor license notices remain in the corresponding source directories.

The hardware-tested prior binary is included as a fallback. New naming builds have passed host tests but have not been independently booted in the packaging environment. Pi is single-core and CPU-rendered; SSH is experimental and diagnostic-only. See the source repository's `docs/VALIDATION.md` and `NOTICE.md`.
