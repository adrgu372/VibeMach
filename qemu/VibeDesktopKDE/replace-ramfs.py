#!/usr/bin/env python3
"""Replace exactly the demo ELF in the original VRF1 archive."""
import struct
import sys
from pathlib import Path
src, demo, dst = map(Path, sys.argv[1:])
d = src.read_bytes()
magic, n = struct.unpack_from('<4sI', d)
assert magic == b'VRF1'
pos = 8
out = bytearray(d[:8])
found = 0
for _ in range(n):
    h = d[pos:pos+72]
    assert len(h) == 72
    name = h[:64].split(b'\0')[0]
    size, zero = struct.unpack_from('<II', h, 64)
    assert zero == 0
    pos += 72
    data = d[pos:pos+size]
    assert len(data) == size
    pos += (size+7)&~7
    if name == b'/bin/desktop-demo':
        data = demo.read_bytes()
        found += 1
    out += h[:64]+struct.pack('<II', len(data), 0)+data+b'\0'*((-len(data))%8)
assert pos == len(d) and found == 1
dst.write_bytes(out)
