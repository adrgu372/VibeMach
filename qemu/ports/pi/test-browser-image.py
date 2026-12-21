#!/usr/bin/env python3
"""Verify the Pi SD image's desktop and interactive USB console in QEMU."""

import argparse
from importlib import import_module
import lzma
import os
from pathlib import Path
import selectors
import shutil
import socket
import struct
import subprocess
import tempfile
import time


qmp_command = import_module("test-boot").qmp_command
PROMPT = b"\nvm> "


def test(image, qemu):
    with tempfile.TemporaryDirectory(prefix="vibemach-pi-image-") as directory:
        work = Path(directory)
        card = work / "card.img"
        with lzma.open(image, "rb") as source, card.open("wb") as target:
            shutil.copyfileobj(source, target)
        with card.open("rb") as source:
            boot_lba, = struct.unpack_from("<I", source.read(512), 454)
        volume = f"{card}@@{boot_lba * 512}"
        for name in ("kernel8.img", "bcm2710-rpi-zero-2-w.dtb", "cmdline.txt"):
            subprocess.run(["mcopy", "-i", volume, f"::/{name}", str(work / name)], check=True)
        bootargs = (work / "cmdline.txt").read_text().strip()
        endpoint = work / "qmp"
        command = [
            qemu, "-M", "raspi3ap", "-accel", "tcg,thread=multi", "-display", "none",
            "-serial", "stdio", "-monitor", "none", "-kernel", "kernel8.img",
            "-dtb", "bcm2710-rpi-zero-2-w.dtb", "-append", bootargs,
            "-drive", f"if=sd,file={card},format=raw", "-device", "usb-kbd,port=1",
            "-qmp", f"unix:{endpoint},server=on,wait=off",
        ]
        with subprocess.Popen(command, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, bufsize=0) as guest:
            try:
                exercise(guest, endpoint)
            finally:
                guest.terminate()
                try:
                    guest.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    guest.kill()
                    guest.wait()


def exercise(guest, endpoint):
    pending = bytearray()
    with selectors.DefaultSelector() as waiting, socket.socket(socket.AF_UNIX) as qmp:
        waiting.register(guest.stdout, selectors.EVENT_READ)

        def wait_for(marker, timeout=30):
            end = time.monotonic() + timeout
            while marker not in pending:
                if not waiting.select(max(0, end - time.monotonic())):
                    raise RuntimeError(f"Missing {marker!r}; guest output: {pending[-1500:]!r}")
                data = os.read(guest.stdout.fileno(), 65536)
                if not data:
                    raise RuntimeError(f"Guest exited waiting for {marker!r}: {pending[-1500:]!r}")
                pending.extend(data)
            stop = pending.index(marker) + len(marker)
            answer = bytes(pending[:stop])
            del pending[:stop]
            return answer

        def send(command):
            guest.stdin.write(command + b"\n")

        def check(command, marker):
            send(command)
            answer = wait_for(PROMPT)
            if marker not in answer:
                raise RuntimeError(f"{command!r} did not produce {marker!r}: {answer!r}")

        boot = wait_for(b"[PI] First desktop frame presented", timeout=90)
        if b"[DESKTOP] Native desktop 1920x1080 ready" not in boot or b"FAIL" in boot:
            raise RuntimeError(f"Desktop boot failed: {boot[-1500:]!r}")
        if b"Root device attached" not in boot:
            wait_for(b"Root device attached")
        qmp.settimeout(4)
        qmp.connect(str(endpoint))
        with qmp.makefile("rwb", buffering=0) as stream:
            stream.readline()
            qmp_command(stream, "qmp_capabilities")

            def key(*names):
                qmp_command(stream, "send-key", {
                    "keys": [{"type": "qcode", "data": name} for name in names],
                    "hold-time": 60,
                })
                time.sleep(0.18)

            key("ctrl", "alt", "f1")
            wait_for(PROMPT)
            print("[PI] PASS default desktop and USB shortcut to console", flush=True)

            check(b"dash -c 'echo dash-ok | (read line; echo $line)'", b"\r\ndash-ok\r\n")
            send(b"dash -i")
            wait_for(b"$ ")
            for name in ("e", "c", "h", "o", "spc", "p", "i", "ret"):
                key(name)
            wait_for(b"\r\npi\r\n")
            wait_for(b"$ ")
            key("ctrl", "d")
            if b"exit status 0" not in wait_for(PROMPT):
                raise RuntimeError("Dash did not exit cleanly")

            send(b"nano /disk/pi-nano-test.txt")
            wait_for(b"Write Out")
            for name in ("a", "c", "left", "b"):
                key(name)
            key("ctrl", "o")
            wait_for(b"File Name to Write")
            key("ret")
            wait_for(b"Wrote 1 line")
            key("ctrl", "x")
            if b"exit status 0" not in wait_for(PROMPT):
                raise RuntimeError("Nano did not exit cleanly")
            check(b"cat /disk/pi-nano-test.txt", b"\r\nabc\r\n")
            print("[PI] PASS Dash input and Nano navigation, save and readback via USB", flush=True)

            check(b"run /disk/chmod 0200 /disk/pi-nano-test.txt", b"exit status 0")
            check(b"cat /disk/pi-nano-test.txt", b"error -13")
            check(b"run /disk/chmod u+r /disk/pi-nano-test.txt", b"exit status 0")
            check(b"cat /disk/pi-nano-test.txt", b"\r\nabc\r\n")
            print("[PI] PASS chmod numeric and symbolic modes and EXT4 access checks", flush=True)

            check(b'wifi join "Test SSID" "test password"', b"error -19")
            check(b"run /disk/vibeagent --version", b"VibeAgent 0.1.0\r\nexit status 0")
            check(b"run /disk/vibeagent --config /disk/", b"Config path must name a regular file: /disk/")
            check(b"cp /disk/agent-openai.conf.example /disk/agent.conf", b"committed")
            check(b"create /disk/pi-test-key fixture-only", b"created and committed")
            send(b"run /disk/vibeagent --config /disk/agent.conf --key-file /disk/pi-test-key --chat-only")
            agent = wait_for(b"vibeagent> ")
            if b"VibeAgent 0.1.0 | model: YOUR_MODEL_ID | responses" not in agent:
                raise RuntimeError(f"VibeAgent did not load the config and initialize TLS: {agent!r}")
            send(b"/exit")
            if b"exit status 0" not in wait_for(PROMPT):
                raise RuntimeError("VibeAgent did not exit cleanly")
            print("[PI] PASS VibeAgent config and OpenSSL initialization with BCM2837 entropy", flush=True)

            send(b"run /disk/vibeweb /disk/start.html display")
            wait_for(b"VIBEWEB BROWSER PRESENT", timeout=90)
            key("esc")
            wait_for(PROMPT)
            send(b"exit")
            wait_for(b"[USER] PASS clean shutdown")
            wait_for(b"[PI] HALTED")
            print("[PI] PASS VibeAgent launch, VibeWeb render and return to shell, clean shutdown")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="Built Pi SD image (.img.xz)")
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    args = parser.parse_args()
    test(args.image, args.qemu)
