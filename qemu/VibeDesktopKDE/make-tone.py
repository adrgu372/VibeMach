#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
import math, struct, sys, wave
with wave.open(sys.argv[1], 'wb') as out:
    out.setnchannels(2)
    out.setsampwidth(2)
    out.setframerate(48000)
    for i in range(12000):
        n = int(4500 * math.sin(2*math.pi*440*i/48000) * min(1,i/400,(12000-i)/400))
        out.writeframesraw(struct.pack('<hh',n,n))
