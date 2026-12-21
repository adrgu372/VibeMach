#include "lib.h"
#include "services-test.h"
#include "abi/vm_time.h"
#include "abi/audio_calls.h"

static int time_selftest(void) {
    const uint64_t delay = 2500000;
    struct vm_time before, after, real;
    if (call(VM_SYS_CLOCK_GET, 99, (uintptr_t)&before, 0) != -22 ||
        call(VM_SYS_CLOCK_GET, VM_CLOCK_MONOTONIC, 0x40080000, 0) != -14 ||
        call(VM_SYS_CLOCK_GET, VM_CLOCK_MONOTONIC, (uintptr_t)&before, 0) ||
        call(VM_SYS_NANOSLEEP, UINT64_MAX, 0, 0) != -22 ||
        call(VM_SYS_NANOSLEEP, delay, 0, 0) ||
        call(VM_SYS_CLOCK_GET, VM_CLOCK_MONOTONIC, (uintptr_t)&after, 0))
        return 0;
    uint64_t prior = before.seconds * 1000000000 + before.nanoseconds;
    uint64_t later = after.seconds * 1000000000 + after.nanoseconds;
    if (later < prior || later - prior < delay || after.nanoseconds >= 1000000000)
        return 0;
    long rtc = call(VM_SYS_CLOCK_GET, VM_CLOCK_REALTIME, (uintptr_t)&real, 0);
    if (rtc == -19) {
        print("[TIME] PASS monotonic and nanosleep; RTC unavailable\n");
        return 1;
    }
    if (rtc || real.nanoseconds)
        return 0;
    print("[TIME] PASS monotonic and nanosleep; RTC seconds=");
    number((long)real.seconds);
    print("\n");
    return 1;
}
void _start(void){char b[64];long f=open("/etc/motd",1);if(f<0||read(f,b,8)!=8||seek(f,0,0)!=0||read(f,b,8)!=8||b[0]!='V'||close(f)||read(f,b,1)!=-9||open("/etc/motd",2)!=-30||open("/missing",1)!=-2||read(0,(void*)0x40080000,1)!=-14||write(1,(void*)0x40080000,1)!=-14)goto bad;
 f=open("/",1);if(f<0||readdir(f,b,sizeof(b))<=0||close(f))goto bad;
 f=open("/dev/null",3);if(f<0||write(f,b,8)!=8||read(f,b,8)!=0||close(f))goto bad;
 if(!time_selftest())goto bad;
 print("[VFS] PASS file descriptors, seek, directory, DevFS, pointer checks\n");cat("/etc/motd");
 long h=spawn("/bin/hello");if(h<0||wait(h)!=0||wait(h)!=-3)goto bad;
 print("[USER] PASS ELF spawn and wait\n");int svc=services_test();if(svc){print("[SERVICES] FAIL step ");number(svc);print("\n");goto bad;}
 if(call(49,0,0,0)){f=open("/disk/hello.txt",1);if(f<0||read(f,b,8)!=8||b[0]!='V'||seek(f,0,0)||close(f)||open("/disk/hello.txt",2)!=-30)goto bad;
 h=spawn("/disk/bin/hello");if(h<0||wait(h))goto bad;print("[EXT4] PASS disk read, seek, readonly, ELF spawn\n");
 if(call(49,8,0,0)){char original[64],check[64];f=open("/disk/persist.txt",3);if(f<0||read(f,original,64)!=64||seek(f,0,0)||write(f,original,65)!=-28||seek(f,63,0)!=63||write(f,"xx",2)!=-28||seek(f,0,0)||write(f,original,64)!=64||fsync(f)||seek(f,0,0)||read(f,check,64)!=64||close(f))goto bad;for(unsigned j=0;j<64;j++)if(original[j]!=check[j])goto bad;print("[PERSIST] PASS bounds, write, flush, cache readback\n");}}else print("[EXT4] SKIP disk tests: not mounted\n");if(call(VM_SYS_DESKTOP_AUTO,0,0,0)==1){print("[DESKTOP] Starting session\n");h=spawn("/bin/desktop");if(h>=0){long r=wait(h);if(r)print("[DESKTOP] Session returned an error; serial fallback\n");}}h=spawn("/bin/sh");if(h<0||wait(h)!=0)goto bad;print("[USER] shell exited\n");exit(0);
 bad:print("[USER] FAIL init selftest\n");exit(1);}
