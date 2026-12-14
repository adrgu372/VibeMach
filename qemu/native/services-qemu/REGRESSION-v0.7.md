# VibeMach Native v0.7 - Native Userspace (QEMU virt, AArch64)

Independent extension of the v0.6 QEMU experiment. Does not modify the Pi
kernel, FAT32 or the original Makefile. All previous mandatory guest tests
are run before the userspace phase; failures stop the boot. The new phase
starts PID 1 (`/sbin/init`) after all test tasks have finished. Init performs
VFS syscall checks, spawns `/bin/hello` and waits, then spawns `/bin/sh`.
The shell exits back to init, which shuts QEMU down via PSCI.

## Run the prebuilt image (Linux)

```
qemu-system-aarch64 -accel tcg,thread=multi \
  -M virt,gic-version=2,secure=off,virtualization=off \
  -cpu cortex-a53 -smp 4 -m 128M -nographic -monitor none \
  -kernel native/userspace-qemu/prebuilt/kernel.img
```

In the shell:

```
help
ls /
ls /bin
ls /dev
cat /etc/motd
run /bin/hello
ps
free
echo Hello VibeMach
exit
```

Use absolute paths. Ctrl+A then X exits QEMU if needed. No disk or SD card.

## Build and test from repo root

Requires cross GCC/binutils (or Clang/LLD/llvm-objcopy), host C compiler,
Python 3 and QEMU for the guest test. On Debian/Ubuntu, install
`gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu qemu-system-arm python3`.

```
make -f native/userspace-qemu/Makefile all
make -f native/userspace-qemu/Makefile host-test
make -f native/userspace-qemu/Makefile test
make -f native/userspace-qemu/Makefile run
```

Clang alternative: append `CC_ARM='clang --target=aarch64-none-elf'
LD_ARM=ld.lld OBJCOPY_ARM=llvm-objcopy` to make invocations. The build outputs
`build/userspace-qemu/kernel.img`, `initramfs.vrf` and three `app-*.elf` files.
The generated immutable VRF1 archive is embedded in the image (not an
external Linux cpio initrd). Executables are separately linked ELF64 files
loaded by the kernel from the VFS by path. The original worker ELF remains
embedded for regression tests. The 1 MiB image limit remains enforced.

## VFS API (experimental, not POSIX binary compatible)

AArch64 SVC #0, syscall number x8; arguments x0-x2, result x0; negative errno.
0 exit(status), 2 getpid(), 6 sleep(ticks), 32 wait(handle), 40 open(path,flags),
41 close(fd), 42 read(fd,buf,len), 43 write(fd,buf,len), 44 lseek(fd,off,whence),
45 readdir(fd,buf,len) returns a NUL-terminated immediate child name or 0 at
end, 46 spawn(path) returns generation-tagged handle, 47 thread_state(index),
48 free_pool_bytes(). Flags 1 read, 2 write, 3 both. Standard fd 0-2 are
console. Absolute canonical paths only. Maximum I/O size 4096 bytes.

VFS has a bounded immutable node namespace, 12 descriptors per process,
independent positions, regular files, directories, console, null. Write to
archive files is forbidden. `read`/`write` validate the complete user buffer
using resident user PTEs and access permissions; no direct raw VA access.
Nonresident or read-only output buffers fail with EFAULT. The console is
polled; empty reads return EAGAIN and the shell sleeps before retrying.
No general mount table, writable filesystem, pipe, FD inheritance or dup,
POSIX ABI, external task termination, process orphan adoption or dynamic
Mach ports yet. Spawn permits only one outstanding child per parent; no
command-line argument/environment vectors. `exec`/`fork` are retained in
regression phase but are not exposed in the interactive ABI yet. The
filesystem and console calls use the scheduler's global lock. No VirtIO,
SDHOST, FAT32, EXT4 or persistent writes are linked in.

## Verification

ARM64 cross-compiled with Clang. Host scheduler/VM/lifecycle suite passed
80,000 dispatches and allocations, and the new host VFS test passed with
ASan/UBSan. The guest test script waits for shell prompts and checks output,
including the previous regression tests, an ELF launch and clean shutdown.
QEMU was not available in the build environment, so guest execution has not
yet been verified. See REGRESSION-v0.6.md for the previous test architecture.
