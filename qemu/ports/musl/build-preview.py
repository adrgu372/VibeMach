#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Rebuild an isolated preview from the original boot RAMFS."""
import argparse, hashlib, os, pathlib, shutil, struct, subprocess, tempfile
Q = pathlib.Path(__file__).resolve().parents[2]
ROOT = Q.parents[1]
PORT = Q / 'ports/musl'
P = Q / 'native/services-qemu'
def run(*args):
    subprocess.run([str(x) for x in args], cwd=Q, check=True)
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--clang',action='store_true')
    ap.add_argument('--full-app',type=pathlib.Path,help='Optional independently built full musl ELF')
    ap.add_argument('--selfhost',action='store_true',help='Use extended SDK namespace and new shell')
    ap.add_argument('--output',choices=['selfhost-preview','selfhost-full','package-preview','package-full','developer-full'],help='Separate output directory')
    ap.add_argument('--package',action='store_true',help='Replace old package manager and desktop with verified package edition builds')
    ap.add_argument('--extra',action='append',default=[],metavar='GUEST=HOST')
    args=ap.parse_args()
    if bool(args.output)!=args.selfhost:ap.error('--selfhost and --output must be used together')
    if args.package != bool(args.output and args.output.startswith(('package-','developer-'))):ap.error('Use --package with package-preview, package-full or developer-full')
    out=ROOT/(args.output or ('musl-full' if args.full_app else 'musl-preview'))
    version=(Q/'VERSION').read_text().strip()
    if out.exists(): raise SystemExit(f'Output already exists: {out}; move it aside before rebuilding.')
    cross=os.environ.get('CROSS_COMPILE','aarch64-linux-gnu-')
    cc=['clang','--target=aarch64-none-elf'] if args.clang else [cross+'gcc']
    ld='ld.lld' if args.clang else cross+'ld'
    ar='llvm-ar' if args.clang else cross+'ar'
    objcopy='llvm-objcopy' if args.clang else cross+'objcopy'
    flags=['-mcpu=cortex-a53','-mstrict-align','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-pic','-fno-pie','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-mno-outline-atomics','-Os','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation','-I'+str(P),'-I'+str(P/'abi')]
    if args.clang: flags+=['-Wno-initializer-overrides']
    with tempfile.TemporaryDirectory(prefix='vibemach-musl-') as tmp:
        w=pathlib.Path(tmp)
        subset=PORT/'upstream-subset'
        objects=[]
        for line in (subset/'UPSTREAM-BLOBS.txt').read_text().splitlines():
            if not line or line.startswith('#'):continue
            expected,rel=line.split();src=subset/rel;b=src.read_bytes()
            if hashlib.sha1(b'blob '+str(len(b)).encode()+b'\0'+b).hexdigest()!=expected: raise SystemExit('Upstream blob mismatch: '+rel)
            obj=w/(src.stem+'.o');run(*cc,*flags,'-Wno-error=parentheses','-I'+str(subset/'include'),'-c',src,'-o',obj);objects.append(obj)
        run(ar,'rcs',w/'libmusl-subset.a',*objects)
        run(*cc,*flags,'-I'+str(subset/'include'),'-c',PORT/'probe.c','-o',w/'probe.o')
        run(*cc,*flags,'-c',PORT/'bridge.c','-o',w/'bridge.o')
        run(ld,'-nostdlib','-T',P/'abi/user.ld','-z','max-page-size=4096',w/'probe.o',w/'bridge.o',w/'libmusl-subset.a','-o',w/'musl-probe.elf')
        ram=(ROOT/'initramfs.vrf').read_bytes();assert ram[:4]==b'VRF1'
        apps=[('/bin/musl-probe',w/'musl-probe.elf')]
        if args.full_app:apps.append(('/bin/musl-test',args.full_app.resolve()))
        # Parse old VRF1 rather than inserting duplicates. Existing bytes stay exact.
        pos=8; records={}
        for _ in range(struct.unpack_from('<I',ram,4)[0]):
            name=ram[pos:pos+64].split(b'\0',1)[0].decode('ascii');size,flags0=struct.unpack_from('<II',ram,pos+64)
            if flags0 or name in records or pos+72+size>len(ram):raise SystemExit('Invalid base VRF1')
            records[name]=ram[pos+72:pos+72+size];pos+=72+((size+7)&~7)
        if pos!=len(ram):raise SystemExit('Invalid base VRF1 length')
        if args.selfhost:
            run(*cc,*flags,'-DVM_VERSION="'+version+'"','-I'+str(Q/'sdk/include'),'-c',P/'apps/sh.c','-o',w/'sh.o')
            run(*cc,*flags,'-I'+str(Q/'sdk/include'),'-c',Q/'sdk/src/strings.c','-o',w/'strings.o')
            run(ld,'-nostdlib','-T',P/'abi/user.ld','-z','max-page-size=4096',w/'sh.o',w/'strings.o','-o',w/'sh.elf')
            records['/bin/sh']=(w/'sh.elf').read_bytes()
            for extra in args.extra:
                name,sep,path=extra.partition('=')
                if args.package and name in ('/bin/vibepkg','/bin/desktop') and sep:
                    records[name]=pathlib.Path(path).resolve().read_bytes();continue
                if not sep or not name.startswith(('/bin/','/etc/','/usr/bin/','/usr/lib/','/usr/include/vibecc/')) or name in records or len(name.encode('ascii'))>=64:raise SystemExit('Invalid/duplicate SDK entry: '+name)
                apps.append((name,pathlib.Path(path).resolve()))
        for name,path in apps:
            if name in records:raise SystemExit('Duplicate initramfs entry: '+name)
            records[name]=path.read_bytes()
        data=bytearray(b'VRF1'+struct.pack('<I',len(records)))
        for name,b in records.items():
            if len(b)>8*1024*1024:raise SystemExit('File exceeds SDK archive limit: '+name)
            data+=name.encode('ascii').ljust(64,b'\0')+struct.pack('<II',len(b),0)+b+b'\0'*((-len(b))%8)
        (w/'initramfs.vrf').write_bytes(data)
        run(*cc,*flags,'-c',P/'worker.S','-o',w/'worker.o');run(ld,'-nostdlib','-T',P/'abi/user.ld','-z','max-page-size=4096',w/'worker.o','-o',w/'worker.elf')
        payload=(P/'payload.S').read_text().replace('build/services-qemu/worker.elf',str(w/'worker.elf')).replace('build/services-qemu/initramfs.vrf',str(w/'initramfs.vrf'))
        (w/'payload.S').write_text(payload)
        for name,src in [('boot',P/'boot.S'),('main',P/'main.c'),('native_entry',P/'abi/native_entry.S'),('payload',w/'payload.S')]:
            run(*cc,*flags,*(['-DVM_SELFHOST=1'] if args.selfhost else []),'-DVM_VERSION="'+version+'"','-c',src,'-o',w/(name+'.o'))
        run(ld,'-nostdlib','-T',P/'linker.ld','-z','max-page-size=4096',*[w/(x+'.o') for x in ('boot','main','native_entry','payload')],'-o',w/'kernel.elf')
        run(objcopy,'-O','binary',w/'kernel.elf',w/'kernel.img')
        out.mkdir()
        for name in ('kernel.img','initramfs.vrf','musl-probe.elf','libmusl-subset.a'):shutil.copyfile(w/name,out/name)
        if args.full_app:shutil.copyfile(args.full_app,out/'musl-test.elf')
        (out/'SHA256SUMS').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n' for p in sorted(out.iterdir())))
        print('[BUILD] ARM64 kernel and genuine five-function musl probe:',out)
if __name__=='__main__':main()
