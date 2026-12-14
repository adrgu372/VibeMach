#!/usr/bin/env python3
"""Assemble a regular-file MBR disk image from a FAT32 partition image."""
import os
import shutil
import struct
import sys
from pathlib import Path

SECTOR = 512
START = 2048
SECTORS = 262144  # 128 MiB FAT32 partition

def chs(lba):
    c, rem = divmod(lba, 255 * 63)
    h, s = divmod(rem, 63)
    if c > 1023:
        return bytes((254, 255, 255))
    return bytes((h, (s + 1) | ((c >> 2) & 0xC0), c & 0xFF))

def main():
    part, target = map(Path, sys.argv[1:])
    if not part.is_file() or part.stat().st_size != SECTORS * SECTOR:
        raise SystemExit('Incorrect FAT partition file size')
    if target.exists() or target.is_symlink():
        raise SystemExit('Refusing to overwrite an existing target')
    with part.open('rb') as f:
        bpb = f.read(SECTOR)
    if (bpb[510:512] != b'\x55\xaa' or bpb[82:90] != b'FAT32   '
        or struct.unpack_from('<H', bpb, 11)[0] != SECTOR
        or struct.unpack_from('<I', bpb, 28)[0] != START
        or struct.unpack_from('<I', bpb, 32)[0] != SECTORS):
        raise SystemExit('Unexpected FAT32 boot sector geometry')
    mbr = bytearray(SECTOR)
    mbr[440:444] = b'VIBE'
    mbr[446:462] = struct.pack('<B3sB3sII', 0x80, chs(START), 0x0C,
                               chs(START + SECTORS - 1), START, SECTORS)
    mbr[510:512] = b'\x55\xaa'
    with target.open('xb') as out, part.open('rb') as src:
        out.write(mbr)
        out.seek(START * SECTOR)
        shutil.copyfileobj(src, out, 1024 * 1024)
        out.flush()
        os.fsync(out.fileno())
    if target.stat().st_size != (START + SECTORS) * SECTOR:
        raise SystemExit('Unexpected disk image size')
    print('MBR: FAT32 LBA, start 2048, 262144 sectors; image 129 MiB')

if __name__ == '__main__':
    main()
