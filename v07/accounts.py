#!/usr/bin/env python3
"""Build a private VRF1 boot image, never storing plaintext passwords."""
import ctypes, getpass, os, re, struct, subprocess, sys, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def validate(password):
    if not 1<=len(password)<=72 or any(b<32 or b>126 for b in password):
        raise ValueError('Use 1 to 72 printable ASCII characters')
def prompt(name):
    while True:
        pw=getpass.getpass(name+' password: ').encode()
        try:
            validate(pw)
        except ValueError:
            print('Use 1 to 72 printable ASCII characters (no diacritics). Try again.',file=sys.stderr)
            continue
        if pw==getpass.getpass('Repeat: ').encode():
            return verifier(pw)
        print('Passwords differ. Try again.',file=sys.stderr)

def verifier(password):
    validate(password)
    lib=ctypes.CDLL('libcrypt.so.1')
    lib.crypt_gensalt.restype=lib.crypt.restype=ctypes.c_char_p
    salt=lib.crypt_gensalt(b'$2b$',12,os.urandom(16),16)
    if not salt:raise ValueError('bcrypt unavailable')
    h=lib.crypt(password,salt)
    if not h or not re.fullmatch(rb'\$2b\$12\$[./A-Za-z0-9]{53}',h):raise ValueError('bcrypt failed')
    return h.decode()
def build(base,out,accounts):
    if not 2<=len(accounts)<=32 or next(iter(accounts))!='root':raise ValueError('Need root then 1..31 users')
    records=[];passwd=[];groups=[]
    for i,(name,h) in enumerate(accounts.items()):
        if not re.fullmatch('[a-z][a-z0-9_-]{0,30}',name) or not re.fullmatch(r'\$2b\$12\$[./A-Za-z0-9]{53}',h):
            raise ValueError('Invalid account')
        uid=999+i if i else 0
        passwd.append(f'{name}:x:{uid}:{uid}:{name}:/disk:/bin/sh\n')
        groups.append(f'{name}:x:{uid}:\n')
        records.append('{"%s","%s",%d},\n'%(name,h,999+i if i else 0))
    with tempfile.TemporaryDirectory() as td:
        d=Path(td)
        from greeter_font import generate
        generate(ROOT,d/'glyphs.inc')
        (d/'accounts.inc').write_text(''.join(records))
        subprocess.run([ROOT/'unix/out/sdk/vmcc','-Os','-I'+td,'-I'+str(ROOT/'source/qemu/native/services-qemu'),Path(__file__).with_name('login.c'),'-o',d/'login'],check=True)
        login=(d/'login').read_bytes()
    data=base.read_bytes()
    magic,n=struct.unpack_from('<4sI',data)
    if magic!=b'VRF1':raise ValueError('Invalid VRF')
    pos=8;entries={}
    for _ in range(n):
        name,size,flags=struct.unpack_from('<64sII',data,pos)
        name=name.rstrip(b'\0');pos+=72
        if flags or name in entries or pos+size>len(data):raise ValueError('Invalid VRF entry')
        entries[name]=data[pos:pos+size];pos+=(size+7)&~7
    if pos!=len(data) or b'/sbin/session' in entries:raise ValueError('Unexpected base image')
    target='build/services-qemu/app-session.elf'
    subprocess.run(['make','-C',ROOT/'source/qemu','-f','native/services-qemu/Makefile',target],check=True)
    desktop='build/services-qemu/app-desktop.elf'
    subprocess.run(['make','-C',ROOT/'source/qemu','-f','native/services-qemu/Makefile',desktop],check=True)
    entries[b'/bin/desktop']=(ROOT/'source/qemu'/desktop).read_bytes()
    entries[b'/sbin/session']=(ROOT/'source/qemu'/target).read_bytes()
    entries[b'/sbin/init']=login
    entries[b'/etc/passwd']=''.join(passwd).encode()
    entries[b'/etc/group']=''.join(groups).encode()
    with out.open('xb') as f:
        os.fchmod(f.fileno(),0o600)
        f.write(struct.pack('<4sI',magic,len(entries)))
        for name,value in entries.items():
            f.write(struct.pack('<64sII',name,len(value),0)+value+b'\0'*(-len(value)%8))
if __name__=='__main__':
    if len(sys.argv)<4:sys.exit('accounts.py BASE.vrf NEW.vrf NAME [NAME ...]')
    names=['root']+sys.argv[3:]
    if len(names)>32 or len(set(names))!=len(names) or any(not re.fullmatch('[a-z][a-z0-9_-]{0,30}',n) for n in names):
        sys.exit('Use 1 to 31 distinct valid usernames. Root is added automatically.')
    print('Passwords: 1 to 72 printable ASCII characters (no diacritics).',file=sys.stderr)
    try:
        users={name:prompt(name) for name in names}
    except (EOFError,KeyboardInterrupt):
        sys.exit('\nCancelled before writing the login image.')
    build(Path(sys.argv[1]),Path(sys.argv[2]),users)
