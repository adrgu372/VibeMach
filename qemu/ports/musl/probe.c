/* SPDX-License-Identifier: GPL-3.0-only */
#include "bridge.h"
#include <string.h>
#include <stdlib.h>
#define P(x) ((long)(uintptr_t)(x))
#define S(n,a,b,c,d,e,f) __vibe_musl_syscall(n,a,b,c,d,e,f)
static void say(const char *s){S(64,1,P(s),strlen(s),0,0,0);}
static void check(int yes,const char *label){if(!yes){say("MUSL ABI PROBE FAIL: ");say(label);say("\n");S(93,1,0,0,0,0,0);for(;;){}}}
static int cmp(const void *a,const void *b){int x=*(const int*)a,y=*(const int*)b;return (x>y)-(x<y);}
void _start(void){
    const int v[]={2,4,8,16,32};int key=16;
    check(strlen("VibeMach")==8&&strcmp("a","b")<0&&strncmp("abcd","abce",3)==0&&memcmp("abc","abd",3)<0,"upstream string functions");
    check(bsearch(&key,v,5,sizeof(int),cmp)==v+3,"upstream bsearch");
    check(S(172,0,0,0,0,0,0)>0,"getpid");
    char cwd[64];check(S(17,P(cwd),sizeof cwd,0,0,0,0)>0,"getcwd");
    long fd=S(56,-100,P("/etc/motd"),0,0,0,0);check(fd>=0,"openat");
    struct vm_musl_kstat st;check(S(80,fd,P(&st),0,0,0,0)==0&&st.size>0,"fstat");
    long mem=S(222,0,8192,0,0x22,-1,0);check(mem>=0x80040000L,"mmap guard");
    check(S(226,mem+4096,4096,3,0,0,0)==0,"mprotect");
    check(S(63,fd,mem,1,0,0,0)==-14,"guard rejects read target");
    check(S(63,fd,mem+4096,64,0,0,0)>0,"read into lazy page");
    check(S(57,fd,0,0,0,0,0)==0&&S(215,mem,8192,0,0,0,0)==0,"close/unmap");
    fd=S(56,-100,P("/bin"),040000,0,0,0);check(fd>=0,"open directory");
    unsigned char entry[128];check(S(61,fd,P(entry),sizeof entry,0,0,0)>=24,"getdents64");
    check(S(57,fd,0,0,0,0,0)==0,"close directory");
    struct vm_musl_timespec t;check(S(113,1,P(&t),0,0,0,0)==0&&t.nsec>=0&&t.nsec<1000000000L,"clock");
    unsigned char random[16];long n=-11;struct vm_musl_timespec pause={0,20000000};
    for(int i=0;i<100&&n==-11;i++){n=S(278,P(random),sizeof random,0,0,0,0);if(n==-11)S(101,P(&pause),0,0,0,0,0);}
    check(n==sizeof random,"entropy");
    const char *path="/disk/musl-abi-probe.txt";
    fd=S(56,-100,P(path),1|0100|0200,0666,0,0);check(fd>=0,"exclusive file create (use disposable disk)");
    const char msg[]="musl bridge\n";check(S(64,fd,P(msg),sizeof msg-1,0,0,0)==sizeof msg-1,"file write");
    check(S(82,fd,0,0,0,0,0)==0&&S(57,fd,0,0,0,0,0)==0,"fsync close");
    fd=S(56,-100,P(path),0,0,0,0);check(fd>=0,"reopen");char buf[32];
    check(S(63,fd,P(buf),sizeof buf,0,0,0)==sizeof msg-1&&memcmp(buf,msg,sizeof msg-1)==0,"persistent read");
    check(S(57,fd,0,0,0,0,0)==0&&S(35,-100,P(path),0,0,0,0)==0,"remove test file");
    check(S(220,0,0,0,0,0,0)==-38,"unsupported clone");
    say("MUSL ABI PROBE PASS\n");S(93,0,0,0,0,0,0);for(;;){}
}
/* Compiler helper for the standalone probe, not part of the musl subset. */
void *memcpy(void *dst,const void *src,size_t n){unsigned char *d=dst;const unsigned char *s=src;for(size_t i=0;i<n;i++)d[i]=s[i];return dst;}
void *memset(void *dst,int c,size_t n){unsigned char *d=dst;for(size_t i=0;i<n;i++)d[i]=(unsigned char)c;return dst;}
