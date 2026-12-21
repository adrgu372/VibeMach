#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
import re,sys
fn='';count=0
for line in open(sys.argv[1]):
    m=re.match(r'^[0-9a-f]+ <([^>]+)>:',line)
    if m:fn=m.group(1)
    if re.search(r'\bsvc\s+#?(?:0x)?0\b',line):
        if fn!='vm_musl_native' and fn!='__vibe_musl_syscall':raise SystemExit('Unexpected raw SVC #0 in '+fn)
        count+=1
if not count:raise SystemExit('No native SVC instruction found')
print('[ABI] Raw SVC #0 limited to adapter')
