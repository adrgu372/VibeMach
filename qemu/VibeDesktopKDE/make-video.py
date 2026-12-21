#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Small original animated test pattern, no third-party media.
import sys
from pathlib import Path
w,h=128,72
out=bytearray(f'YUV4MPEG2 W{w} H{h} F10:1 Ip A1:1 C420jpeg\n'.encode())
for t in range(24):
    out.extend(b'FRAME\n')
    out.extend(220 if (x-t*4)%w<25 and 20<y<52 else 32+(x*120//w) for y in range(h) for x in range(w))
    out.extend(64+((x+t*2)%64)*2 for y in range(h//2) for x in range(w//2))
    out.extend(192-((y+t)%36)*3 for y in range(h//2) for x in range(w//2))
Path(sys.argv[1]).write_bytes(out)
