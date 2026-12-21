#!/usr/bin/env python3
"""Sign a local VPKG bundle with an existing Ed25519 key."""

import argparse
import hashlib
import hmac
from pathlib import Path
import struct
import subprocess
import tempfile

from vibepkg import MAX_PAYLOAD, write_atomic


DOMAIN = b"VibeMach/VibeUpdate/v1\0"
ED25519_SPKI = bytes.fromhex("302a300506032b6570032100")


def public_key(key):
    exported = subprocess.check_output(["openssl", "pkey", "-in", str(key), "-pubout", "-outform", "DER"])
    if not exported.startswith(ED25519_SPKI) or len(exported) != len(ED25519_SPKI) + 32:
        raise ValueError("An Ed25519 private key is required")
    return exported[len(ED25519_SPKI):]


def signed_update(key, package):
    with package.open("rb") as source:
        data = source.read(1024 * 1024 + 1)
    if len(data) < 96 or data[:4] != b"VPKG":
        raise ValueError("Expected a VPKG bundle")
    version, size, reserved = struct.unpack_from("<III", data, 4)
    if len(data) != 96 + size or not ((version == 1 and reserved == 0 and 64 <= size <= MAX_PAYLOAD) or (version == 2 and 1 <= reserved <= 8 and 72 * reserved <= size <= 1024 * 1024 - 96)):
        raise ValueError("Invalid VPKG header or payload size")
    digest = hashlib.sha256(data[:64] + data[96:]).digest()
    if not hmac.compare_digest(digest, data[64:96]):
        raise ValueError("VPKG integrity check failed")
    public_key(key)
    with tempfile.TemporaryDirectory(prefix="vibeupdate-") as directory:
        message = Path(directory) / "message"
        message.write_bytes(DOMAIN + digest)
        signature = subprocess.check_output(["openssl", "pkeyutl", "-sign", "-rawin", "-inkey",
                                             str(key), "-in", str(message)])
    if len(signature) != 64:
        raise ValueError("Unexpected Ed25519 signature size")
    return struct.pack("<4sI", b"VUPD", 1) + signature + data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="operation", required=True)
    sign = sub.add_parser("sign")
    sign.add_argument("key", type=Path)
    sign.add_argument("package", type=Path)
    sign.add_argument("output", type=Path)
    export = sub.add_parser("public")
    export.add_argument("key", type=Path)
    export.add_argument("output", type=Path)
    args = parser.parse_args()
    inputs = [args.key]
    if args.operation == "sign":
        inputs.append(args.package)
    if any(item.resolve() == args.output.resolve() for item in inputs):
        parser.error("The output must be separate from the key and input package")
    try:
        body = signed_update(args.key, args.package) if args.operation == "sign" else public_key(args.key)
        write_atomic(args.output, body)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
