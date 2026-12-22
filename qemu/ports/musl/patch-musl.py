#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Apply the experimental static, threaded VibeMach port to a pinned musl tree."""
import pathlib, re, subprocess, sys
root=pathlib.Path(sys.argv[1]).resolve()
PIN='0784374d561435f7c787a555aeab8ede699ed298'
if len(sys.argv)==2:
    if subprocess.check_output(['git','-C',root,'rev-parse','HEAD'],text=True).strip()!=PIN:
        raise SystemExit('Wrong musl revision')
    if subprocess.check_output(['git','-C',root,'status','--porcelain'],text=True):
        raise SystemExit('Expected pristine musl source')
elif sys.argv[2:]!=['--verified-1.2.5-tar'] or (root/'VERSION').read_text().strip()!='1.2.5':
    raise SystemExit('Wrong verified musl tar version')
h=root/'arch/aarch64/syscall_arch.h'
s=['/* VibeMach static port: Linux numbers stay inside EL0. */',
   '#define __SYSCALL_LL_E(x) (x)', '#define __SYSCALL_LL_O(x) (x)',
   '__attribute__((visibility("hidden"))) long __vibe_musl_syscall(long,long,long,long,long,long,long);',
   '#define IPC_64 0']
for n in range(7):
    args=['a'+str(i) for i in range(n)]
    signature=', '.join(['long n']+['long '+a for a in args])
    call=', '.join(['n']+args+['0']*(6-n))
    s.append(f'static inline long __syscall{n}({signature}) {{ return __vibe_musl_syscall({call}); }}')
h.write_text('\n'.join(s)+'\n')
p=root/'src/env/__init_tls.c';s=p.read_text();old='if (!r) libc.can_do_threads = 1;'
if s.count(old)!=1:raise SystemExit('Unexpected upstream TLS startup')
p.write_text(s.replace(old,'if (!r) libc.can_do_threads = 1; /* experimental native pthreads */'))
# Native wrappers live in bridge.c, including atomic unmap-and-exit.
for name in ('clone.s','__unmapself.s'):
    p=root/'src/thread/aarch64'/name
    if not p.is_file():raise SystemExit('Missing upstream '+name)
    p.write_text('.text\n/* VibeMach implementation in bridge.c */\n')
# Single-thread posix_spawn with a private fork and existing CLOEXEC error pipe.
# The kernel refuses fork from a multi-thread task, so this is not yet a
# general browser process launcher. Do not emulate CLONE_VM or share stacks.
p=root/'src/process/posix_spawn.c';s=p.read_text()
old="\tpid = __clone(child, stack+sizeof stack,\n\t\tCLONE_VM|CLONE_VFORK|SIGCHLD, &args);"
if s.count(old)!=1:raise SystemExit("Unexpected upstream posix_spawn")
s=s.replace('#include "fdop.h"','#include "fdop.h"\n#include "fork_impl.h"')
s=s.replace('\tchar stack[1024+PATH_MAX];\n','')
s=s.replace(old,"\tpid = __syscall(SYS_clone, SIGCHLD, 0);\n\tif (!pid) { __post_Fork(0); child(&args); _exit(127); }")
p.write_text(s)
# Preserve explicit /etc/resolv.conf. With no nameserver, take the
# configured IPv4 resolver from the kernel's DHCP/static configuration.
p=root/'src/network/resolvconf.c';s=p.read_text()
old='\t\t__lookup_ipliteral(conf->ns, "127.0.0.1", AF_UNSPEC);\n\t\tnns = 1;'
new="""        extern uint32_t __vibe_dns_server(void);
        uint32_t dns=__vibe_dns_server();
        if (!dns) { errno=ENETUNREACH; return -1; }
        conf->ns[0]=(struct address){.family=AF_INET};
        for (unsigned j=0;j<4;j++) conf->ns[0].addr[j]=(uint8_t)(dns>>(24-8*j));
        nns=1;"""
if s.count(old)!=1:raise SystemExit('Unexpected upstream resolv.conf fallback')
p.write_text(s.replace(old,new))
# Cancellation-point assembly keeps its public symbols and remaps registers.
p=root/'src/thread/aarch64/syscall_cp.s'
p.write_text('''.text
.global __cp_begin
.hidden __cp_begin
.global __cp_end
.hidden __cp_end
.global __cp_cancel
.hidden __cp_cancel
.hidden __cancel
.global __syscall_cp_asm
.hidden __syscall_cp_asm
.hidden __vibe_musl_syscall
.type __syscall_cp_asm,%function
__syscall_cp_asm:
__cp_begin:
    ldr w0,[x0]
    cbnz w0,__cp_cancel
    mov x0,x1
    mov x1,x2
    mov x2,x3
    mov x3,x4
    mov x4,x5
    mov x5,x6
    mov x6,x7
    b __vibe_musl_syscall
__cp_end:
    ret
__cp_cancel:
    b __cancel
''')
# Never execute an untranslated Linux syscall number with native SVC #0.
# Unsupported direct assembly syscall paths trap the process instead.
for p in root.rglob('*'):
    if not p.is_file() or 'aarch64' not in p.parts or p.suffix not in {'.s','.S','.h','.c'}:continue
    s=p.read_text();t=re.sub(r'\bsvc\s+#?0\b','svc #1',s)
    if s!=t:p.write_text(t)
print('[PORT] Patched pinned musl AArch64: static, experimental per-thread TLS, syscall adapter; raw direct Linux SVC blocked')


# VibeMach experimental mallocng tuning.
p = root / "src/malloc/mallocng/malloc.c"
s = p.read_text()

changes = [
    (
        "while (i<2 && 4*small_cnt_tab[sc][i] > usage)",
        "while (i<2 && 4*small_cnt_tab[sc][i] > usage && usage<16)"
    ),
    (
        "while (!(cnt&1) && 4*cnt > usage)",
        "while (!(cnt&1) && 4*cnt > usage && (usage<16 || size>4096))"
    ),
    (
        "int nosmall = is_bouncing(sc);",
        "int nosmall = is_bouncing(sc) || (usage>=16 && size<=4096);"
    )
]

for old, new in changes:
    assert s.count(old) == 1
    s = s.replace(old, new)

p.write_text(s)

p = root / "src/malloc/mallocng/free.c"
s = p.read_text()

old = "if (!is_bouncing(sc)) return 1;"
new = "if (!is_bouncing(sc) && g->maplen>16) return 1;"

assert s.count(old) == 1
p.write_text(s.replace(old, new))

print("[PORT] VibeMach mallocng tuning enabled")
