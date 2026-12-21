#!/usr/bin/env python3
"""Boot the shared kernel on QEMU's BCM2837 model and drive its EL0 shell."""

import hashlib
import json
import os
from pathlib import Path
import re
import selectors
import socket
import struct
import subprocess
import sys
import tempfile
import time


def qmp_command(stream, name, arguments=None):
    request = {"execute": name, "arguments": arguments or {}}
    stream.write(json.dumps(request).encode() + b"\n")
    while True:
        line = stream.readline()
        if not line:
            raise RuntimeError(f"QMP disconnected during {name}")
        reply = json.loads(line)
        if "return" in reply:
            return
        if "error" in reply:
            raise RuntimeError(f"QMP {name}: {reply['error']['desc']}")


def usb_keys(stream, keys, enter=True):
    for key in ((*keys, "ret") if enter else keys):
        qmp_command(stream, "send-key", {
            "keys": [{"type": "qcode", "data": key}], "hold-time": 35,
        })
        time.sleep(0.13)


def sd_fixture(directory, corrupt=False, wifi=False, settings=False):
    card = directory / "test.img"
    payload = directory / "verify.txt"
    boot_lba, card_sectors = 2048, 131072
    with card.open("wb") as disk:
        disk.truncate(card_sectors * 512)
        mbr = bytearray(512)
        mbr[450] = 0x0c
        struct.pack_into("<II", mbr, 454, boot_lba, card_sectors - boot_lba)
        mbr[510:] = b"\x55\xaa"
        disk.write(mbr)
    content = b"".join(f"VibeMach Pi SD sector check {i:03d}\n".encode() for i in range(90))
    payload.write_bytes(content)
    subprocess.run(["mkfs.fat", "-F32", "-s", "1", f"--offset={boot_lba}", str(card)], check=True)
    volume = f"{card}@@{boot_lba * 512}"
    subprocess.run(["mmd", "-i", volume, "::test"], check=True)
    subprocess.run(["mcopy", "-i", volume, str(payload), "::test/verify.txt"], check=True)
    if settings:
        config = directory / "desktop.cfg"
        config.write_bytes(b"language=ro\ntheme=light\nwallpaper=solid\n")
        subprocess.run(["mcopy", "-i", volume, str(config), "::desktop.cfg"], check=True)
    if wifi:
        subprocess.run(["mmd", "-i", volume, "::wifi"], check=True)
        firmware = directory / "fw.bin"
        nvram = directory / "nvram.txt"
        firmware.write_bytes(bytes(64))
        nvram.write_bytes(b"fixture=unavailable-radio\n")
        for file in (firmware, nvram):
            subprocess.run(["mcopy", "-i", volume, str(file), f"::wifi/{file.name}"], check=True)
    if corrupt:
        with card.open("r+b") as disk:
            disk.seek(boot_lba * 512)
            bpb = disk.read(512)
            reserved = struct.unpack_from("<H", bpb, 14)[0]
            fat_size, root = struct.unpack_from("<I4xI", bpb, 36)
            data_lba = boot_lba + reserved + bpb[16] * fat_size
            root_lba = data_lba + (root - 2) * bpb[13]
            disk.seek(root_lba * 512)
            block = bytearray(disk.read(512))
            for entry in range(0, len(block), 32):
                if not block[entry]:
                    block[entry] = 0xe5
            disk.seek(root_lba * 512)
            disk.write(block)
            for copy in range(bpb[16]):
                disk.seek((boot_lba + reserved + copy * fat_size) * 512 + root * 4)
                disk.write(struct.pack("<I", root))
    return card, content


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").digest()


def check_scanout(stream, path, cursor=None, light=False):
    qmp_command(stream, "screendump", {"filename": str(path)})
    signature, size, maximum, pixels = path.read_bytes().split(b"\n", 3)
    if signature != b"P6" or size != b"640 480" or maximum != b"255":
        raise SystemExit("Unexpected Pi scanout screenshot format")
    if len(pixels) != 640 * 480 * 3:
        raise SystemExit("Unexpected Pi scanout screenshot length")
    panel = (10 * 640 + 20) * 3
    panel_background = "edf2f7" if light else "182638"
    panel_accent = "496da1" if light else "4c80ba"
    if pixels[:3] != bytes.fromhex(panel_background) or pixels[panel:panel + 3] != bytes.fromhex(panel_accent):
        raise SystemExit(f"Compositor pixels missing or reordered; see {path}")
    if light:
        wallpaper = (45 * 640 + 16) * 3
        glyph_color = bytes.fromhex("20344e")
        if pixels[wallpaper:wallpaper + 3] != bytes.fromhex("d0dbec") or glyph_color not in pixels[:640 * 25 * 3]:
            raise SystemExit(f"Configured wallpaper or Romanian menu text is missing; see {path}")
    if cursor:
        x, y = cursor
        at = (y * 640 + x) * 3
        return pixels[at:at + 3] == b"\xff\xff\xff"
    return True


def test(qemu, image, dtb, log, mode=None):
    command = [
        qemu, "-M", "raspi3b", "-accel", "tcg,thread=multi", "-display", "none",
        "-monitor", "none", "-serial", "stdio", "-kernel", image, "-dtb", dtb,
    ]
    if mode not in (None, "root", "hub", "sd", "sd-corrupt", "display", "display-settings", "wifi"):
        raise SystemExit(f"Unknown test mode {mode}")

    with tempfile.TemporaryDirectory(prefix="vibemach-pi-") as directory:
        temporary = Path(directory)
        endpoint = temporary / "qmp"
        port = "1.1" if mode == "hub" else "1"
        if mode == "hub":
            command.extend(["-device", "usb-hub,port=1"])
        if mode in ("root", "hub"):
            command.extend(["-device", f"usb-kbd,id=keyboard,port={port}"])
        if mode == "display":
            command.extend(["-device", "usb-hub,port=1",
                            "-device", "usb-kbd,port=1.1", "-device", "usb-mouse,port=1.2"])
        if mode in ("root", "hub", "display", "display-settings"):
            command.extend(["-qmp", f"unix:{endpoint},server=on,wait=off"])
        if mode in ("sd", "sd-corrupt", "wifi", "display-settings"):
            card, content = sd_fixture(temporary, corrupt=mode == "sd-corrupt",
                                       wifi=mode == "wifi", settings=mode == "display-settings")
            before = digest(card)
            command.extend(["-drive", f"if=sd,file={card},format=raw"])
            if mode == "wifi":
                command.extend(["-append", "vibemach.wifi=on"])
            test_guest(command, endpoint, port, log, mode, content)
            if digest(card) != before:
                raise SystemExit("Boot disk changed during the read-only test")
            if mode == "sd":
                print("[PI] PASS SDHOST geometry, FAT32 nested read, write refusal, and exact image check")
            elif mode == "sd-corrupt":
                print("[PI] PASS cyclic FAT32 directory rejected and no partial mount exposed")
            elif mode == "wifi":
                print("[PI] PASS unavailable CYW43 radio fallback, status syscall, and scan refusal")
            else:
                print("[PI] PASS Romanian, light theme and solid wallpaper loaded from FAT32")
        else:
            test_guest(command, endpoint, port, log, mode)


def test_guest(command, endpoint, port, log, mode, content=None):
    output = bytearray()
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as guest, selectors.DefaultSelector() as waiting, \
            socket.socket(socket.AF_UNIX) as qmp:
        waiting.register(guest.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + 40

        def wait_for(token, count=1):
            while output.count(token) < count:
                timeout = max(0, deadline - time.monotonic())
                if not waiting.select(timeout):
                    raise SystemExit(f"Missing {token.decode()}; see {log}")
                chunk = os.read(guest.stdout.fileno(), 65536)
                if not chunk:
                    raise SystemExit(f"Guest exited before {token.decode()}; see {log}")
                output.extend(chunk)
                if b"[SMP] FAIL" in output:
                    raise SystemExit(f"Guest reported a kernel failure; see {log}")

        try:
            wait_for(b"vm> ")
            if mode in ("root", "hub"):
                qmp.settimeout(4)
                qmp.connect(str(endpoint))
                with qmp.makefile("rwb", buffering=0) as stream:
                    if "QMP" not in json.loads(stream.readline()):
                        raise SystemExit("Missing QEMU monitor greeting")
                    qmp_command(stream, "qmp_capabilities")
                    attached = b"Attached at hub 1 port 1" if mode == "hub" else b"Root device attached"
                    detached = b"Detached from hub 1 port 1" if mode == "hub" else b"Root device detached"
                    wait_for(attached)
                    usb_keys(stream, "help")
                    wait_for(b"help ls cat echo")
                    wait_for(b"vm> ", count=2)
                    qmp_command(stream, "device_del", {"id": "keyboard"})
                    wait_for(detached)
                    qmp_command(stream, "device_add", {"driver": "usb-kbd", "id": "replug", "port": port})
                    wait_for(attached, count=2)
                    usb_keys(stream, "exit")
            else:
                if mode == "display":
                    wait_for(b"640x480 double buffer")
                    wait_for(b"Attached at hub 1 port 2")
                    guest.stdin.write(b"run /sbin/windowserver\n")
                    guest.stdin.flush()
                    wait_for(b"[WINDOWSERVER] PASS two isolated clients published through private Mach ports")
                    wait_for(b"userspace compositor and display present; input devices=2")
                    qmp.settimeout(4)
                    qmp.connect(str(endpoint))
                    with qmp.makefile("rwb", buffering=0) as stream:
                        if "QMP" not in json.loads(stream.readline()):
                            raise SystemExit("Missing QEMU monitor greeting")
                        qmp_command(stream, "qmp_capabilities")
                        capture = Path(log).resolve().with_suffix(".ppm")
                        if not check_scanout(stream, capture, (320, 240)):
                            raise SystemExit(f"Initial software cursor missing; see {capture}")
                        qmp_command(stream, "input-send-event", {"events": [
                            {"type": "rel", "data": {"axis": "x", "value": 37}},
                            {"type": "rel", "data": {"axis": "y", "value": 29}},
                        ]})
                        for _ in range(25):
                            if check_scanout(stream, capture, (357, 269)):
                                break
                            time.sleep(0.08)
                        else:
                            raise SystemExit(f"USB mouse did not move the software cursor; see {capture}")
                        usb_keys(stream, ("esc",), enter=False)
                    wait_for(b"[WINDOWSERVER] PASS clients reaped and display released")
                    wait_for(b"vm> ", count=2)
                if mode == "display-settings":
                    guest.stdin.write(b"run /sbin/windowserver --once\n")
                    guest.stdin.flush()
                    wait_for(b"[DESKTOP] language=ro theme=light wallpaper=solid")
                    wait_for(b"[WINDOWSERVER] PASS clients reaped and display released")
                    wait_for(b"vm> ", count=2)
                    qmp.settimeout(4)
                    qmp.connect(str(endpoint))
                    with qmp.makefile("rwb", buffering=0) as stream:
                        if "QMP" not in json.loads(stream.readline()):
                            raise SystemExit("Missing QEMU monitor greeting")
                        qmp_command(stream, "qmp_capabilities")
                        check_scanout(stream, Path(log).resolve().with_suffix(".ppm"), light=True)
                if mode == "sd":
                    wait_for(b"Card ready (131072 sectors")
                    wait_for(b"[FAT32] mounted /boot read-only")
                    guest.stdin.write(b"cat /boot/test/verify.txt\n")
                    guest.stdin.flush()
                    wait_for(content.replace(b"\n", b"\r\n"))
                    wait_for(b"vm> ", count=2)
                    guest.stdin.write(b"append /boot/test/verify.txt refusal\n")
                    guest.stdin.flush()
                    wait_for(b"error -30")
                    wait_for(b"vm> ", count=3)
                if mode == "sd-corrupt":
                    wait_for(b"[FAT32] boot volume unavailable (-5)")
                    guest.stdin.write(b"ls /boot\n")
                    guest.stdin.flush()
                    wait_for(b"error -2")
                    wait_for(b"vm> ", count=2)
                if mode == "wifi":
                    wait_for(b"[SDIO] Initializing Arasan for WiFi")
                    wait_for(b"[PI-WIFI] Bring-up unavailable (-19)")
                    guest.stdin.write(b"wifi status\n")
                    guest.stdin.flush()
                    wait_for(b"Wi-Fi unavailable")
                    wait_for(b"vm> ", count=2)
                    guest.stdin.write(b"wifi scan\n")
                    guest.stdin.flush()
                    wait_for(b"error -19")
                    wait_for(b"vm> ", count=3)
                guest.stdin.write(b"exit\n")
                guest.stdin.flush()
            wait_for(b"[PI] HALTED")
        finally:
            guest.terminate()
            try:
                guest.wait(timeout=5)
            except subprocess.TimeoutExpired:
                guest.kill()
                guest.wait()
            output.extend(guest.stdout.read())
            Path(log).write_bytes(output)

    required = (
        b"[PI] PASS Device Tree memory and PL011", b"[PMM] PASS RAM-sized frame pool",
        b"[SMP] online mask=0x000000000000000f", b"[SMP] PASS all mandatory checks",
        b"[USER] PASS ELF spawn and wait", b"[USER] PASS clean shutdown", b"[PI] HALTED",
    )
    for token in required:
        if token not in output:
            raise SystemExit(f"Missing {token.decode()}; see {log}")
    for cpu in range(4):
        pattern = rf"\[SMP\] CPU {cpu} timer IRQs=[1-9][0-9]* IPI=[1-9][0-9]*"
        if not re.search(pattern.encode(), output):
            raise SystemExit(f"Missing timer or mailbox interrupt on CPU {cpu}; see {log}")
    if b"FAIL" in output:
        raise SystemExit(f"Guest reported a failure; see {log}")
    if mode in ("root", "hub"):
        if output.count(attached) != 2 or output.count(detached) != 1:
            raise SystemExit(f"Unexpected USB attachment changes; see {log}")
        print(f"[PI] PASS DWC2 {mode} keyboard input and unplug/replug")
    if mode == "display":
        print("[PI] PASS userspace compositor, double-buffer scanout, USB pointer and Escape")
    print("[PI] PASS four cores, timer and mailbox IRQs, SMP/VM/IPC, and EL0 shell")


if __name__ == "__main__":
    test(*sys.argv[1:])
