#!/usr/bin/env python3
"""Two QEMU boots on a disposable disk, then optional independent e2fsck."""
import datetime, os, re, selectors, subprocess, sys, time, tempfile, shutil, pathlib, struct, gzip, socket, threading
qemu, image, disk = sys.argv[1:4]
repo = pathlib.Path(__file__).resolve().parents[2]
version = (repo / "VERSION").read_text().strip()
rtc_date = '2024-01-02T03:04:05'
rtc_epoch = int(datetime.datetime.fromisoformat(rtc_date).replace(tzinfo=datetime.timezone.utc).timestamp())
memory = os.environ.get('QEMU_MEMORY', '128M')
cores = int(os.environ.get('QEMU_CORES', '4'))
cancel_only = sys.argv[4:] == ['--cancel']
smoke_only = sys.argv[4:] == ['--smoke']
file_only = sys.argv[4:] == ['--file']
posix_only = sys.argv[4:] == ['--posix']
multi_only = len(sys.argv)==6 and sys.argv[4]=='--multi'
wide_only = sys.argv[4:] == ['--wide']
bulk_only = sys.argv[4:] == ['--bulk']
package_only = len(sys.argv) == 6 and sys.argv[4] == '--vibepkg'
update_only = len(sys.argv) == 6 and sys.argv[4] == '--vibeupdate'
settings_only = sys.argv[4:] == ['--vibesettings']
desktop_preview = sys.argv[4:] == ['--desktop-preview']
fixtures = pathlib.Path(sys.argv[4]) if len(sys.argv)>4 and not (cancel_only or smoke_only or file_only or posix_only or multi_only or wide_only or bulk_only or package_only or update_only or settings_only or desktop_preview) else None

def boot(disk, commands, expected, readonly=False, extra=(), expected_exits=None):
    drive=f'file={disk},format=raw,if=none,id=vd0,'+('readonly=on' if readonly else 'cache=writeback')
    args=[qemu,'-accel','tcg,thread=multi','-M','virt,gic-version=2,secure=off,virtualization=off','-cpu','cortex-a53','-smp',str(cores),'-m',memory,'-rtc',f'base={rtc_date},clock=vm','-nographic','-monitor','none','-global','virtio-mmio.force-legacy=false','-drive',drive,'-device','virtio-blk-device,drive=vd0','-object','rng-random,id=vrng,filename=/dev/urandom','-device','virtio-rng-device,rng=vrng','-kernel',image]
    args.extend(extra)
    p=subprocess.Popen(args,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,bufsize=0)
    sel=selectors.DefaultSelector();sel.register(p.stdout,selectors.EVENT_READ)
    log=bytearray();cursor=0;deadline=time.monotonic()+(120 if extra else 90);commands=iter(commands)
    try:
        while True:
            left=deadline-time.monotonic()
            if left<=0 or not sel.select(left): raise RuntimeError('QEMU test timeout')
            data=os.read(p.stdout.fileno(),4096)
            if not data: break
            sys.stdout.buffer.write(data);sys.stdout.buffer.flush();log.extend(data)
            while True:
                pos=log.find(b'vm> ',cursor)
                if pos<0: break
                cursor=pos+4
                cmd=next(commands,None)
                if cmd is not None:p.stdin.write(cmd.encode()+b'\n');p.stdin.flush()
        if p.wait(timeout=5): raise RuntimeError('QEMU nonzero status')
        common=[f'[SMP] VibeMach Native {version} '.encode(),b'[MACH] PASS priority inheritance and private futex',b'[MACH] PASS child suspend, resume and default signals',b'[VIBEKIT] PASS VirtIO entropy via DMA',b'[VIBEKIT] PASS Device Tree, PL011 and VirtIO matching',f'; CPUs={cores}\r\n'.encode(),b'[BIO] PASS eight in-flight reads',b'[BIO] PASS deferred filesystem calls=',b'[VM] PASS mandatory VM checks',b'[LIFE] PASS mandatory lifecycle checks',b'[SMP] PASS all mandatory checks',b'[VFS] PASS file descriptors',b'[USER] PASS ELF spawn and wait',b'[SERVICES] PASS blocking pipe',b'[SERVICES] PASS resource cleanup',b'[EXT4] PASS disk read, seek, readonly, ELF spawn',b'[USER] PASS clean shutdown']
        missing = [x.decode(errors='replace') for x in common+expected if x not in log]
        failures = [line.decode(errors='replace') for line in log.splitlines() if b'FAIL' in line]
        exits = [int(x) for x in re.findall(rb'exit status (-?\d+)', log)]
        wrong_exits = any(exits) if expected_exits is None else exits != expected_exits
        if missing or failures or wrong_exits:
            raise RuntimeError(f'guest checks: missing={missing}; failures={failures}; exit statuses={exits}')
        memory_spec = re.fullmatch(r'(\d+)([mMgG]?)', memory)
        if memory_spec:
            multiple = 1024 if memory_spec.group(2).lower() == 'g' else 1
            expected_ram = f'RAM MiB={int(memory_spec.group(1)) * multiple}\r\n'.encode()
            if expected_ram not in log:
                raise RuntimeError('FDT RAM does not match the QEMU configuration')
            expected_pages = int(memory_spec.group(1)) * multiple * 256
            if f'[PMM] PASS RAM-sized frame pool; total={expected_pages} '.encode() not in log:
                raise RuntimeError('Physical page allocator does not reflect configured RAM')
        clock = re.search(rb'\[TIME\] PASS monotonic and nanosleep; RTC seconds=(\d+)', log)
        if not clock or not rtc_epoch <= int(clock.group(1)) <= rtc_epoch + (120 if extra else 90):
            raise RuntimeError('Guest realtime does not match the QEMU RTC')
        return log
    finally:
        sel.close()
        if p.poll() is None:p.kill();p.wait()

if desktop_preview:
    with tempfile.TemporaryDirectory(prefix='vibemach-preview-') as tmp:
        work = pathlib.Path(tmp) / 'preview.ext4'
        shutil.copyfile(disk, work)
        log = boot(work, [
            'echo Salut VibeMach | wc -w',
            'grep -in vibemach /etc/motd',
            'run /bin/desktop --once',
            'run /bin/desktop --video-smoke',
            'run /sbin/windowserver --once',
            'exit',
        ], [b'2\r\n', b'1:VibeMach Native',
            b'[DISPLAY] VirtIO GPU scanout 1920x1080 XRGB8888',
            b'[DESKTOP] Native KDE-style desktop 1920x1080 ready',
            b'[GPU] partial present frames=',
            b'[VIDEO] PASS native Y4M file',
            b'[WINDOWSERVER] PASS two isolated clients',
            b'[WINDOWSERVER] PASS clients reaped and display released'],
            extra=['-device','virtio-gpu-device','-device','virtio-keyboard-device',
                   '-device','virtio-mouse-device','-netdev','user,id=vn0',
                   '-device','virtio-net-device,netdev=vn0'], expected_exits=[0,0,0])
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        print('[PREVIEW] PASS shell filters, Full HD desktop, isolated clients and clean filesystem')
    sys.exit(0)

if update_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-update-') as tmp:
        directory = pathlib.Path(tmp)
        work = directory / 'update.ext4'
        shutil.copyfile(disk, work)
        builder = repo / 'sdk/tools/vibepkg.py'
        signer = repo / 'sdk/tools/vibeupdate.py'
        trusted, other = directory / 'trusted.pem', directory / 'other.pem'
        public = directory / 'trusted.pub'
        for key in (trusted, other):
            subprocess.run(['openssl', 'genpkey', '-algorithm', 'ED25519', '-out', str(key)], check=True)
        subprocess.run([sys.executable, str(signer), 'public', str(trusted), str(public)], check=True)

        def inject(file):
            subprocess.run(['debugfs', '-w', '-R', f'write {file} /{file.name}', str(work)], check=True)

        inject(public)
        for name, release, signing_key in [('first', '1.0.0', trusted), ('second', '2.0.0', trusted),
                                           ('wrong', '3.0.0', other)]:
            bundle, update = directory / f'{name}.vpk', directory / f'{name}.vup'
            subprocess.run([sys.executable, str(builder), 'signed-demo', release, sys.argv[5], str(bundle)], check=True)
            subprocess.run([sys.executable, str(signer), 'sign', str(signing_key), str(bundle), str(update)], check=True)
            inject(update)
        bytes_signed = (directory / 'second.vup').read_bytes()
        tampered = directory / 'tampered.vup'
        tampered.write_bytes(bytes_signed[:8] + bytes([bytes_signed[8] ^ 1]) + bytes_signed[9:])
        inject(tampered)

        updater = 'run /bin/vibeupdate'
        trust = '/disk/trusted.pub'
        log = boot(work, [
            f'{updater} apply /disk/first.vup',
            f'{updater} verify-update /disk/first.vup {trust}',
            f'{updater} apply /disk/first.vup {trust}',
            f'{updater} apply /disk/tampered.vup {trust}',
            f'{updater} apply /disk/wrong.vup {trust}',
            f'{updater} apply /disk/second.vup {trust}',
            f'{updater} apply /disk/first.vup {trust}',
            'exit',
        ], [
            b'[VIBEPKG] error -2', b'[VIBEUPDATE] verified signed signed-demo 1.0.0',
            b'[VIBEUPDATE] applied signed signed-demo 2.0.0', b'[VIBEUPDATE] applied signed signed-demo 1.0.0',
        ], expected_exits=[1, 0, 0, 1, 1, 0, 0])
        if log.count(b'[VIBEUPDATE] signature or public key rejected') != 2:
            raise RuntimeError('The wrong key and modified signature were not both rejected')
        boot(work, ['run /bin/vibepkg list', 'run /bin/vibepkg run signed-demo', 'exit'],
             [b'\nsigned-demo 1.0.0'], expected_exits=[0, 0])
        listing = subprocess.run(['debugfs', '-R', 'ls -p /apps/signed-demo', str(work)], check=True,
                                 capture_output=True).stdout
        if b'/3.0.0/' in listing or b'/2.0.0/' not in listing:
            raise RuntimeError('Signed update disk state disagrees with accepted versions')
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
        print('[VIBEUPDATE] PASS Ed25519 verification, trust refusal, signed rollback and reboot')
    sys.exit(0)

if settings_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-settings-') as tmp:
        work = pathlib.Path(tmp) / 'settings.ext4'
        shutil.copyfile(disk, work)
        settings = 'run /bin/vibesettings'
        boot(work, [
            f'{settings} set language ro', f'{settings} set theme light',
            f'{settings} set wallpaper solid', f'{settings} set language bad', 'exit',
        ], [b'[VIBESETTINGS] language=ro theme=light wallpaper=solid',
            b'[VIBESETTINGS] error -22'], expected_exits=[0, 0, 0, 1])
        verify = pathlib.Path(tmp) / 'desktop.cfg'
        subprocess.run(['debugfs', '-R', f'dump /desktop.cfg {verify}', str(work)], check=True)
        if verify.read_bytes() != b'language=ro\ntheme=light\nwallpaper=solid\n':
            raise RuntimeError('The desktop settings were changed by a refused selection')
        boot(work, [f'{settings} show', 'run /sbin/windowserver --once', 'exit'],
             [b'[VIBESETTINGS] language=ro theme=light wallpaper=solid',
              b'[DESKTOP] language=ro theme=light wallpaper=solid',
              b'[WINDOWSERVER] PASS clients reaped and display released'],
             extra=['-device', 'virtio-gpu-device'], expected_exits=[0, 0])
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
        print('[VIBESETTINGS] PASS Romanian, theme and wallpaper persistence after reboot')
    sys.exit(0)

if package_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-pkg-') as tmp:
        directory = pathlib.Path(tmp)
        work = directory / 'test.ext4'
        shutil.copyfile(disk, work)
        first = pathlib.Path(sys.argv[5]).read_bytes()
        second = first.replace(b'Hello from independent EL0 ELF!', b'Hallo from independent EL0 ELF!', 1)
        if first == second:
            raise RuntimeError('Package fixture is missing its version message')
        builder = repo / 'sdk/tools/vibepkg.py'
        descriptor = directory / 'demo.elf'
        for suffix, version_name, payload in [('a', '1.0.0', first), ('b', '2.0.0', second),
                                               ('bad', '3.0.0', second), ('collision', '1.0.0', second)]:
            descriptor.write_bytes(payload)
            bundle = directory / f'{suffix}.vpk'
            subprocess.run([sys.executable, str(builder), 'hello', version_name, str(descriptor),
                            str(bundle)], check=True)
            if suffix == 'bad':
                data = bundle.read_bytes()
                bundle.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
            subprocess.run(['debugfs', '-w', '-R', f'write {bundle} /{suffix}.vpk', str(work)], check=True)

        executable = 'run /bin/vibepkg'
        boot(work, [
            f'{executable} install /disk/a.vpk',
            f'{executable} run hello',
            f'{executable} install /disk/b.vpk',
            f'{executable} run hello',
            f'{executable} install /disk/bad.vpk',
            f'{executable} install /disk/collision.vpk',
            f'{executable} install /disk/b.vpk',
            f'{executable} activate hello 1.0.0',
            f'{executable} list',
            'exit',
        ], [
            b'[VIBEPKG] installed hello 1.0.0', b'[VIBEPKG] installed hello 2.0.0',
            b'Hallo from independent EL0 ELF!', b'[VIBEPKG] checksum mismatch',
            b'[VIBEPKG] error -17', b'[VIBEPKG] activated hello 1.0.0', b'\nhello 1.0.0',
        ], expected_exits=[0, 0, 0, 0, 1, 1, 0, 0, 0])
        log = boot(work, [f'{executable} list', f'{executable} run hello', 'exit'],
                   [b'\nhello 1.0.0'], expected_exits=[0, 0])
        if log.count(b'Hello from independent EL0 ELF!') < 3 or b'Hallo from independent EL0 ELF!' in log:
            raise RuntimeError('The reboot selected the wrong package version')

        def contents(path):
            target = directory / 'inspected'
            target.unlink(missing_ok=True)
            subprocess.run(['debugfs', '-R', f'dump {path} {target}', str(work)], check=True)
            return target.read_bytes()

        if contents('/apps/hello/active') != b'1.0.0' or contents('/apps/hello/1.0.0') != first or \
                contents('/apps/hello/2.0.0') != second:
            raise RuntimeError('Installed package bytes failed independent disk verification')
        listing = subprocess.run(['debugfs', '-R', 'ls -p /apps/hello', str(work)], check=True,
                                 capture_output=True).stdout
        if b'3.0.0' in listing:
            raise RuntimeError('The corrupted package left an installed executable')
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
        print('[VIBEPKG] PASS install, repeat install, corruption/conflict refusal, rollback and reboot')
    sys.exit(0)

if bulk_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-bulk-') as tmp, socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as echo:
        work=pathlib.Path(tmp)/'test.ext4'
        shutil.copyfile(disk,work)
        echo.bind(('127.0.0.1',0));echo.settimeout(0.25)
        received=[];stop=threading.Event()
        def echo_worker():
            while not stop.is_set():
                try: data,peer=echo.recvfrom(2048)
                except socket.timeout: continue
                received.append(data);echo.sendto(data,peer)
        thread=threading.Thread(target=echo_worker,daemon=True);thread.start()
        try:
            log=boot(work,["run /bin/runtime-fixture 'two words' \"\" end",f'run /bin/net-fixture {echo.getsockname()[1]}','run /bin/desktop-demo --once','exit'],[
                b'[RUNTIME] PASS CRT argc/argv/envp, heap/realloc, formatting and VirtIO entropy',
                b'[TERMIOS] PASS native canonical PTY, echo and EOF',
                b'[SHM] PASS suspended launch, shared read-only and writable frames, reference lifetime',
                b'[SANDBOX] PASS irreversible capability drop, disk mutation denial and child inheritance',
                b'[NET] PASS native VirtIO Net UDP loopback through host echo (3 datagrams)',
                b'[DESKTOP] PASS shared client surface, userspace compositor', b'input devices=2',
                b'[DISPLAY] VirtIO GPU scanout ',b'[INPUT] VirtIO input online',
            ],extra=['-netdev','user,id=vn0','-device','virtio-net-device,netdev=vn0','-device','virtio-gpu-device','-device','virtio-keyboard-device','-device','virtio-mouse-device'])
        finally:
            stop.set();thread.join(timeout=2)
        if log.count(b'exit status 0')!=3: raise RuntimeError('missing bulk fixture exits')
        if received != [bytes((i*13+k)%256 for i in range(n)) for k,n in enumerate((17,1200,1))]: raise RuntimeError('host UDP datagram bytes mismatch')
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        print('[BULK] PASS runtime, termios, shared memory, capabilities, real UDP, GPU and input guest checks')
    sys.exit(0)

if wide_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-wide-') as tmp:
        work=pathlib.Path(tmp)/'wide.ext4'
        # Expand the supplied compressed sparse fixture without allocating its holes.
        with gzip.open(disk,'rb') as src, work.open('wb') as dst:
            while True:
                chunk=src.read(1024*1024)
                if not chunk: break
                if chunk.count(0)==len(chunk): dst.seek(len(chunk),1)
                else: dst.write(chunk)
            dst.truncate(dst.tell())
        def debug(cmd):
            return subprocess.check_output(['debugfs','-R',cmd,str(work)],text=True)
        with work.open('rb') as f: f.seek(1024); sb=f.read(1024)
        bpg,ipg=struct.unpack_from('<I',sb,32)[0],struct.unpack_from('<I',sb,40)[0]
        if work.stat().st_size!=1082130432 or bpg!=2048: raise RuntimeError('wide fixture geometry')
        boot(work,['write /disk/wide wide-GDT','ln /disk/wide /disk/wide-alias','stat /disk/wide-alias','exit'],[b'[JBD2] metadata operations enabled',b'persisted bytes: 8',b'size 8 links 2'])
        meta=debug('stat /wide-alias'); m=re.search(r'\bInode:\s+(\d+)',meta)
        if not m or int(m.group(1))<=128*ipg: raise RuntimeError('wide inode not in GDT block two')
        if int(debug('bmap /wide-alias 0').strip())//bpg!=128: raise RuntimeError('wide data outside group 128')
        target=pathlib.Path(tmp)/'bytes.bin'
        subprocess.run(['debugfs','-R',f'dump /wide-alias {target}',str(work)],check=True)
        if target.read_bytes()!=b'wide-GDT': raise RuntimeError('wide content mismatch')
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        boot(work,['rm /disk/wide-alias','truncate /disk/wide 0','stat /disk/wide','exit'],[b'size 0 links 1'])
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        print('[WIDE] PASS QEMU 129 groups, second GDT block, hard links and truncate')
    sys.exit(0)

if multi_only:
    fixture_dir = pathlib.Path(sys.argv[5])
    with tempfile.TemporaryDirectory(prefix='vibemach-multi-') as tmp:
        work=pathlib.Path(tmp)/'multi.ext4'
        output=pathlib.Path(tmp)/'data.bin'
        def debug(cmd):
            return subprocess.check_output(['debugfs','-R',cmd,str(work)],text=True)
        def content(path, expected):
            if output.exists(): output.unlink()
            subprocess.run(['debugfs','-R',f'dump {path} {output}',str(work)],check=True)
            if output.read_bytes()!=expected: raise RuntimeError(f'{path} bytes differ')
        def layout(path, cross=False):
            with work.open('rb') as f: f.seek(1024); sb=f.read(1024)
            bpg=struct.unpack_from('<I',sb,32)[0];ipg=struct.unpack_from('<I',sb,40)[0]
            match=re.search(r'\bInode:\s+(\d+)',debug('stat '+path))
            if not match or int(match.group(1))<=ipg: raise RuntimeError('inode did not leave group zero')
            a=int(debug('bmap '+path+' 0').strip())
            if a<bpg: raise RuntimeError('data not allocated in group one')
            if cross and not 0<int(debug('bmap '+path+' 1').strip())<bpg: raise RuntimeError('file did not cross group boundary')
        shutil.copyfile(disk,work)
        boot(work,['mkdir /disk/group','cp /disk/pattern.bin /disk/group/a','mv /disk/group/a /disk/multi-test','stat /disk/multi-test','exit'],[b'[JBD2] metadata operations enabled',b'size 12345 links 1'])
        layout('/multi-test');content('/multi-test',bytes(k%251 for k in range(12345)))
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        boot(work,['rm /disk/multi-test','rmdir /disk/group','exit'],[b'committed'])
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        # A committed transaction interrupted during primary GDT checkpoint.
        checkpoint=fixture_dir/'multi-crash-checkpoint.ext4'
        shutil.copyfile(checkpoint,work)
        boot(work,['stat /disk/group/cross','exit'],[b'[JBD2] recovery complete',b'size 8192 links 1'])
        layout('/group/cross',True);content('/group/cross',bytes(k%251 for k in range(8192)))
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        boot(work,['rm /disk/group/cross','cp /disk/pattern.bin /disk/group/cross','stat /disk/group/cross','exit'],[b'size 12345 links 1'])
        layout('/group/cross',True);content('/group/cross',bytes(k%251 for k in range(12345)))
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        # Independently replay the same crash fixture using Linux e2fsprogs.
        shutil.copyfile(checkpoint,work)
        rc=subprocess.run(['e2fsck','-p','-E','journal_only',str(work)]).returncode
        if rc>1: raise RuntimeError(f'Linux journal replay failed: {rc}')
        layout('/group/cross',True);content('/group/cross',bytes(k%251 for k in range(8192)))
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        print('[MULTI] PASS guest allocation, cross-group reuse, guest and Linux journal recovery')
    sys.exit(0)

if smoke_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-guest-smoke-') as tmp:
        work = pathlib.Path(tmp) / 'test.ext4'
        shutil.copyfile(disk, work)
        boot(work, ['exit'], [b'[PERSIST] PASS bounds'])
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
    sys.exit(0)

if posix_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-posix-') as tmp:
        work=pathlib.Path(tmp)/'test.ext4'
        shutil.copyfile(disk,work)
        boot(work,['run /bin/posix-fixture','exit'],[
            b'[POSIX] PASS cwd, relative paths, symlink/lstat/readlink and SDK errno',
            b'[PTY] PASS duplex child stdio, blocking stream, EOF, EPIPE and reuse',
            b'exit status 0',
        ])
        # Independent Linux check of the committed fast symlink, without
        # depending on VibeMach's own path resolver or inode parser.
        info=subprocess.check_output(['debugfs','-R','stat /posixdir/link',str(work)],text=True)
        if not re.search(r'Fast link dest: "note"',info) or not re.search(r'Blockcount:\s+0\b',info):
            raise RuntimeError(f'fast symlink inode mismatch: {info}')
        output=pathlib.Path(tmp)/'note.bin'
        subprocess.run(['debugfs','-R',f'dump /posixdir/note {output}',str(work)],check=True)
        if output.read_bytes()!=b'native-sdk': raise RuntimeError('SDK-written file content differs')
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        log=boot(work,['cd /disk/posixdir','pwd','readlink link','cat link','rm link','rm note','cd /','rmdir /disk/posixdir','exit'],[
            b'\r\n/disk/posixdir\r\n',b'\r\nnote\r\n',b'\r\nnative-sdk',b'committed',
        ])
        if b'error -' in log or log.count(b'\r\ncommitted\r\n') != 3: raise RuntimeError('reboot path or cleanup failed')
        subprocess.run(['e2fsck','-fn',str(work)],check=True)
        print('[TEST] PASS native SDK, cwd, symlink persistence and PTY guest checks')
    sys.exit(0)

if file_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-file-') as tmp:
        work = pathlib.Path(tmp) / 'test.ext4'
        shutil.copyfile(disk, work)
        boot(work, ['run /bin/file-fixture', 'exit'], [
            b'[EXT4] PASS writable descriptors, append, open rename, truncate, stat and sync',
            b'[EXT4] PASS sparse file with one allocated block',
            b'[EXT4] PASS mount, open-file unmount refusal and read-only remount',
            b'[VM] PASS native EL0 anonymous map, protect, unmap',
            b'[EXT4] PASS 256 KiB dense and sparse external extent leaf',
            b'[EXT4] PASS 1.25 MiB streamed file',
            b'[EXT4] PASS 64-bit seek, maximum sparse size, copy and truncate',
            b'[EXT4] PASS depth-2 extent tree and hard-link descriptor aliases',
            b'exit status 0',
        ])
        boot(work, ['stat /disk/vfs-renamed', 'stat /disk/vfs-huge', 'stat /disk/vfs-tree', 'exit'], [b'size 7 links 1 uid 0 gid 0',b'size 17592186040320 links 1',b'size 7340032 links 2'])
        output = pathlib.Path(tmp) / 'file.bin'
        subprocess.run(['debugfs', '-R', f'dump /vfs-renamed {output}', str(work)], check=True)
        if output.read_bytes() != b'heX\x00\x00\x00?':
            raise RuntimeError('Descriptor mutation bytes differ after reboot')
        layout = subprocess.check_output(['debugfs', '-R', 'stat /vfs-sparse', str(work)], text=True)
        if not re.search(r'\bBlockcount:\s+8\b', layout):
            raise RuntimeError('Sparse file unexpectedly allocated blocks for holes')
        subprocess.run(['debugfs', '-R', f'dump /vfs-sparse {output}', str(work)], check=True)
        expected = bytearray(65536)
        expected[61440] = ord('S')
        if output.read_bytes() != expected:
            raise RuntimeError('Sparse file bytes differ after reboot')
        size=256*1024
        expected_fragmented=bytearray(size)
        for k in range(0,size//4096,2): expected_fragmented[k*4096+17]=k+1
        for name,expected in [('vfs-large',bytes(k%251 for k in range(size))),('vfs-fragmented',expected_fragmented)]:
            target=pathlib.Path(tmp)/(name+'.bin')
            subprocess.run(['debugfs','-R',f'dump /{name} {target}',str(work)],check=True)
            if target.read_bytes()!=expected: raise RuntimeError(f'{name} bytes differ after reboot')
        layout=subprocess.check_output(['debugfs','-R','stat /vfs-fragmented',str(work)],text=True)
        if not re.search(r'\bBlockcount:\s+264\b',layout): raise RuntimeError('External extent leaf sector count differs')
        target=pathlib.Path(tmp)/'stream.bin'
        subprocess.run(['debugfs','-R',f'dump /vfs-stream {target}',str(work)],check=True)
        if target.read_bytes()!=b''.join(bytes((k+chunk)%251 for k in range(size)) for chunk in range(5)):
            raise RuntimeError('Streamed file bytes differ after reboot')
        # Never dump the 16 TiB sparse file: inspect only its inode and physical blocks.
        layout=subprocess.check_output(['debugfs','-R','stat /vfs-huge',str(work)],text=True)
        if not re.search(r'\bSize:\s+17592186040320\b',layout) or not re.search(r'\bBlockcount:\s+16\b',layout):
            raise RuntimeError('64-bit sparse inode size or sector count differs')
        for logical,offset,value in [(1048576,123,b'hello'),(4294967294,4095,b'Z')]:
            mapped=subprocess.check_output(['debugfs','-R',f'bmap /vfs-huge {logical}',str(work)],text=True).strip()
            if not mapped.isdigit() or not int(mapped): raise RuntimeError('Missing high logical block')
            with work.open('rb') as raw:
                raw.seek(int(mapped)*4096+offset)
                if raw.read(len(value))!=value: raise RuntimeError('High logical block content differs')
        # Independently inspect both hard-link names and the on-disk extent depth.
        stats=[subprocess.check_output(['debugfs','-R','stat /'+name,str(work)],text=True) for name in ('vfs-tree','vfs-tree-alias')]
        ino=[int(re.search(r'\bInode:\s+(\d+)',x).group(1)) for x in stats]
        if ino[0]!=ino[1] or any(not re.search(r'\bLinks:\s+2\b',x) for x in stats): raise RuntimeError('hard-link inode or count mismatch')
        with work.open('rb') as raw:
            raw.seek(4096+8);table=struct.unpack('<I',raw.read(4))[0]
            raw.seek(table*4096+(ino[0]-1)*256+46)
            if struct.unpack('<H',raw.read(2))[0]!=2: raise RuntimeError('extent tree did not reach depth two')
        target=pathlib.Path(tmp)/'tree.bin'
        subprocess.run(['debugfs','-R',f'dump /vfs-tree-alias {target}',str(work)],check=True)
        expected=bytearray(28*size)
        for k in range(896): expected[2*k*4096+17]=k%251+1
        if target.read_bytes()!=expected: raise RuntimeError('deep extent bytes differ after reboot')
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
        print('[TEST] PASS descriptor mutation persistence and independent EXT4 checks')
    sys.exit(0)

if cancel_only:
    with tempfile.TemporaryDirectory(prefix='vibemach-io-cancel-') as tmp:
        work = pathlib.Path(tmp) / 'test.ext4'
        shutil.copyfile(disk, work)
        before = work.read_bytes()
        boot(work, ['run /bin/io-cancel', 'run /bin/orphan', 'run /bin/ports-fixture', 'exit'], [
            b'[BIO] PASS child terminated during actual block I/O',
            b'[MACH] PASS orphan adoption and reaping; adopted=1',
            b'[MACH] PASS port namespaces, SEND delegation and dead-name events',
            b'[MACH] PASS exception port delivery for EL0 trap',
            b'exit status 0',
        ])
        if work.read_bytes() != before:
            raise RuntimeError('cancellation changed the filesystem image')
        subprocess.run(['e2fsck', '-fn', str(work)], check=True)
    sys.exit(0)

with tempfile.TemporaryDirectory(prefix='vibemach-persist-') as tmp:
    work=pathlib.Path(tmp)/'test.ext4';shutil.copyfile(disk,work)
    before=work.read_bytes()
    marker='VibeMach persistent test OK'
    log=boot(work,['mount','ls /disk','cat /disk/persist.txt','write /disk/hello.txt forbidden','write /disk/persist.txt '+marker,'sync','cat /disk/persist.txt','run /disk/bin/hello','capture /bin/hello','exit'],[b'[PERSIST] PASS bounds, write, flush, cache readback',b'ext4 /disk restricted JBD2 metadata + fixed-file rw',b'error -30',b'persisted bytes: 27',b'sync OK',b'exit status 0'])
    captured=log.split(b'vm> capture /bin/hello',1)[1]
    assert b'Hello from independent EL0 ELF!' in captured and b'exit status 0' in captured
    after=work.read_bytes();old=b'VibeMach persistent storage';start=before.find(old);assert start>=0 and before.find(old,start+1)==-1
    expected=bytearray(before);expected[start:start+len(marker)]=marker.encode()
    assert after==expected,'unexpected image changes beyond intended bytes'
    log=boot(work,['cat /disk/persist.txt','exit'],[b'[PERSIST] PASS bounds, write, flush, cache readback',marker.encode()])
    assert b'\r\n'+marker.encode() in log and work.read_bytes()==after
    boot(work,['mount','write /disk/persist.txt denied','exit'],[b'[PERSIST] read-only',b'ext4 /disk ro\r\n',b'error -30'],readonly=True)
    assert work.read_bytes()==after
    boot(work,['create /disk/new.txt journal-test','touch /disk/empty','create /disk/new.txt duplicate','cat /disk/new.txt','ls /disk','exit'],[b'[JBD2] metadata operations enabled',b'created and committed',b'error -17',b'journal-test',b'empty'])
    boot(work,['cat /disk/new.txt','ls /disk','exit'],[b'[JBD2] metadata operations enabled',b'journal-test',b'empty'])
    boot(work,['mkdir /disk/work','mkdir /disk/work/sub','create /disk/work/sub/a old','cp /disk/pattern.bin /disk/work/large','mv /disk/work/sub/a /disk/moved','put /disk/moved updated','truncate /disk/work/large 8192','rmdir /disk/work','cat /disk/moved','exit'],[b'committed',b'error -39',b'updated'])
    boot(work,['truncate /disk/work/large 65536','cp /disk/work/large /disk/work/copy','exit'],[b'vm> truncate /disk/work/large 65536',b'committed'])
    expected_large = bytes(i % 251 for i in range(8192)) + bytes(65536 - 8192)
    for name in ('large', 'copy'):
        output = pathlib.Path(tmp) / (name + '.bin')
        subprocess.run(['debugfs', '-R', f'dump /work/{name} {output}', str(work)], check=True)
        if output.read_bytes() != expected_large:
            raise RuntimeError(f'EXT4 64 KiB file contents differ for {name}')
    subprocess.run(['e2fsck', '-fn', str(work)], check=True)
    boot(work,['cat /disk/moved','ls /disk/work','rm /disk/work/large','rm /disk/work/copy','rmdir /disk/work/sub','rmdir /disk/work','rm /disk/moved','exit'],[b'updated',b'large',b'committed'])
    if shutil.which('e2fsck'):subprocess.run(['e2fsck','-fn',str(work)],check=True)
    else:print('[TEST] e2fsck unavailable; independent filesystem check skipped')
    print('[TEST] PASS persistence, exact image diff, read-only fallback, JBD2 create and reboot')

    if fixtures:
        for phase in ('uncommitted','committed','checkpoint'):
            recovered=pathlib.Path(tmp)/(phase+'.ext4');shutil.copyfile(fixtures/('tx-crash-'+phase+'.ext4'),recovered)
            marker=b'error -2' if phase=='uncommitted' else b'transaction OK'
            boot(recovered,['cat /disk/new.txt','exit'],[b'[JBD2] recovery complete',marker])
            if shutil.which('e2fsck'):subprocess.run(['e2fsck','-fn',str(recovered)],check=True)
            print('[TEST] PASS guest recovery',phase)
