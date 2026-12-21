#!/usr/bin/env python3
"""Build a VPKG v1 bundle for a static VibeMach ARM64 ELF."""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import tempfile


MAX_PAYLOAD = 256 * 1024
CORE_VERSION = r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)"


def bundle(binary, name, version):
    if not re.fullmatch(r"[a-z][a-z0-9-]{0,22}", name):
        raise ValueError("Package name requires 1–23 lowercase letters, digits or hyphens")
    if len(version) > 15 or not re.fullmatch(CORE_VERSION, version):
        raise ValueError("Version requires a MAJOR.MINOR.PATCH value of at most 15 characters")
    if not 64 <= len(binary) <= MAX_PAYLOAD:
        raise ValueError("ELF size must be between 64 and 262144 bytes")
    if binary[:7] != b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HHI", binary, 16) != (2, 183, 1):
        raise ValueError("Expected a little-endian ARM64 executable")
    header = struct.pack("<4sIII32s16s", b"VPKG", 1, len(binary), 0,
                         name.encode("ascii"), version.encode("ascii"))
    digest = hashlib.sha256(header + binary).digest()
    return header + digest + binary


def write_atomic(output, body):
    with tempfile.TemporaryDirectory(prefix="vibepkg-", dir=output.parent) as directory:
        staged = Path(directory) / "package"
        staged.write_bytes(body)
        staged.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name")
    parser.add_argument("version")
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.elf.resolve() == args.output.resolve():
        parser.error("The bundle needs a different path from the ELF")
    try:
        with args.elf.open("rb") as source:
            body = bundle(source.read(MAX_PAYLOAD + 1), args.name, args.version)
        write_atomic(args.output, body)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
