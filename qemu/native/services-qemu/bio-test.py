#!/usr/bin/env python3
"""Exercise real VirtIO DMA and a backend read fault on a disposable disk."""
import pathlib
import subprocess
import sys
import tempfile

qemu, kernel = sys.argv[1:3]
with tempfile.TemporaryDirectory(prefix="vibemach-bio-") as directory:
    work = pathlib.Path(directory)
    disk = work / "scratch.img"
    error_config = work / "blkdebug.conf"
    original = bytearray(64 * 512)
    marker = b"VIBEMACH-BIO-v1\x00"
    original[:len(marker)] = marker
    disk.write_bytes(original)
    error_config.write_text('[inject-error]\nevent = "read_aio"\nsector = "16"\nerrno = "5"\n')
    args = [
        qemu, "-nic", "none", "-accel", "tcg,thread=multi", "-M", "virt,gic-version=2,secure=off,virtualization=off",
        "-cpu", "cortex-a53", "-smp", "4", "-m", "512M", "-nographic", "-monitor", "none",
        "-global", "virtio-mmio.force-legacy=false",
        "-drive", f"file=blkdebug:{error_config}:{disk},if=none,id=vd0,format=raw,werror=report,rerror=report",
        "-device", "virtio-blk-device,drive=vd0", "-kernel", kernel,
    ]
    try:
        result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=15)
    except subprocess.TimeoutExpired as error:
        sys.stdout.buffer.write(error.stdout or b"")
        raise
    sys.stdout.buffer.write(result.stdout)
    expected = (
        b"[BIO] PASS four CPUs, concurrent reads and writes",
        b"[BIO] PASS injected EIO, follow-up read, abandoned DMA, flush",
        b"[BIO] PASS timeout, fenced transport, concurrent timer preemptions=",
    )
    if result.returncode or b"FAIL" in result.stdout or not all(item in result.stdout for item in expected):
        raise SystemExit("QEMU BIO checks failed")
    for cpu in range(4):
        offset = (cpu + 1) * 512
        original[offset:offset + 512] = bytes((cpu * 37 + index) % 256 for index in range(512))
    if disk.read_bytes() != original:
        raise SystemExit("Unexpected changes in BIO scratch image")
    print("[TEST] PASS exact scratch image after concurrent writes and flush")
