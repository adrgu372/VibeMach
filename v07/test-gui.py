#!/usr/bin/env python3
"""Exercise the graphical greeter with a disposable one-character password."""
import json, os, secrets, socket, string, subprocess, tempfile, time
from pathlib import Path
from pexpect.fdpexpect import fdspawn
from accounts import ROOT, build, verifier

os.chdir(ROOT)
with tempfile.TemporaryDirectory() as td:
    d=Path(td)
    password=secrets.choice(string.ascii_lowercase)
    build(ROOT/'developer-full/initramfs.vrf',d/'login.vrf',
          {'root':verifier(secrets.token_hex(16).encode()),'test':verifier(password.encode())})
    subprocess.run(['bash','build-cssfix-kernel.sh',d],check=True,
                   env=dict(os.environ,VM_RAMFS=str(d/'login.vrf')))
    qmp,child=socket.socketpair()
    qmp.settimeout(15)
    args=['qemu-system-aarch64','-M','virt,gic-version=2','-cpu','cortex-a53',
          '-smp','4','-m','512M','-accel','tcg,thread=multi','-display','none',
          '-global','virtio-mmio.force-legacy=false','-device','virtio-rng-device',
          '-device','virtio-gpu-device','-device','virtio-keyboard-device',
          '-netdev','user,id=vn0','-device','virtio-net-device,netdev=vn0',
          '-kernel',str(d/'kernel.img'),'-snapshot','-drive',
          'file=developer-full/disk-template.ext4,format=raw,if=none,id=disk0',
          '-device','virtio-blk-device,drive=disk0','-append',
          'vibemach.desktop=1 vibemach.display=1080p','-chardev',
          f'socket,id=qmp,fd={child.fileno()}','-mon','chardev=qmp,mode=control','-serial','stdio']
    guest=subprocess.Popen(args,pass_fds=(child.fileno(),),stdin=subprocess.PIPE,
                           stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    child.close()
    try:
        log=fdspawn(guest.stdout,encoding='utf-8',timeout=75)
        log.expect_exact('[LOGIN] Graphical login ready')
        stream=qmp.makefile('rb')
        stream.readline()
        def command(op,**kwargs):
            qmp.sendall(json.dumps({'execute':op,'arguments':kwargs}).encode()+b'\n')
            while True:
                result=json.loads(stream.readline())
                if 'event' in result:continue
                if 'return' not in result:raise RuntimeError(result)
                return
        def keys(*seq):
            for key in seq:
                command('send-key',keys=[{'type':'qcode','data':key}],**{'hold-time':100})
                time.sleep(.28)
        command('qmp_capabilities')
        keys('left','a','ret')
        log.expect_exact('Login incorrect')
        time.sleep(2.5)
        keys('right','a','backspace',password,'ret')
        log.expect_exact('Session test uid=1000')
        log.expect_exact('Native desktop 1920x1080 ready')
        print('PASS account switching, rejection, backspace, short password and desktop')
    finally:
        guest.terminate()
        guest.wait(timeout=10)
        qmp.close()
