import os, secrets, shutil, subprocess, tempfile
from pathlib import Path
import pexpect
from accounts import ROOT,build,verifier
os.chdir(ROOT)
with tempfile.TemporaryDirectory() as td:
    d=Path(td)
    users={k:secrets.token_hex(10) for k in ('root','test','alice')}
    build(ROOT/'developer-full/initramfs.vrf',d/'login.vrf',{k:verifier(v.encode()) for k,v in users.items()})
    subprocess.run(['bash','build-cssfix-kernel.sh',d],env=dict(os.environ,VM_RAMFS=str(d/'login.vrf')),check=True)
    subprocess.run(['unix/out/sdk/vmcc','-Os','v07/identity.c','-o',d/'id'],check=True)
    shutil.copyfile('developer-full/disk-template.ext4',d/'disk')
    subprocess.run(['debugfs','-w','-R','write id /identity','disk'],cwd=d,check=True)
    for name,uid in [('test',1000),('alice',1001),('root',0)]:
        cmd='qemu-system-aarch64 -accel tcg,thread=multi -M virt,gic-version=2 -cpu cortex-a53 -smp 4 -m 512M -display none -serial stdio -monitor none -global virtio-mmio.force-legacy=false -device virtio-rng-device -netdev user,id=vn0 -device virtio-net-device,netdev=vn0 -kernel kernel.img -drive file=disk,format=raw,if=none,id=disk0 -device virtio-blk-device,drive=disk0'
        q=pexpect.spawn(cmd,cwd=td,encoding='utf-8',timeout=50,echo=False)
        try:
            q.expect_exact('login: ')
            if uid==1000:
                q.sendline(name);q.expect_exact('password: ');q.sendline('wrong')
                q.expect_exact('Login incorrect');q.expect_exact('login: ')
            q.sendline(name);q.expect_exact('password: ');q.sendline(users[name])
            q.expect_exact([f'Session {name} uid={uid}','Login incorrect'])
            if q.match=='Login incorrect':raise RuntimeError('authentication failed')
            if users[name] in q.before:raise RuntimeError('password echoed')
            q.expect_exact('vm> ');q.sendline(f'run /disk/identity {uid}')
            q.expect_exact('IDENTITY PASS');q.expect_exact('exit status 0');q.expect_exact('vm> ')
            q.sendline('exit');q.expect_exact('[USER] PASS clean shutdown')
            print(name,uid,'PASS',flush=True)
        finally:q.close(force=True)
