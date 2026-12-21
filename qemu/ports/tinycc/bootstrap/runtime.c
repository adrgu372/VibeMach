/* SPDX-License-Identifier: GPL-3.0-only */
/* Small freestanding bootstrap CRT, NOT the musl C library. */
#include <stddef.h>
#include <stdint.h>
static long sys(unsigned n,uintptr_t a,uintptr_t b,uintptr_t c){
    register uintptr_t x0 __asm__("x0")=a,x1 __asm__("x1")=b,x2 __asm__("x2")=c,x8 __asm__("x8")=n;
    __asm__ volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory","cc");return (long)x0;
}
size_t strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
void *memcpy(void *v,const void *s,size_t n){unsigned char *d=v;const unsigned char *p=s;while(n--)*d++=*p++;return v;}
void *memset(void *v,int c,size_t n){unsigned char *d=v;while(n--)*d++=(unsigned char)c;return v;}
long write(int fd,const void *p,size_t n){size_t done=0;while(done<n){size_t k=n-done;if(k>4096)k=4096;long r=sys(43,(uintptr_t)fd,(uintptr_t)p+done,k);if(r<=0)return done?(long)done:r;done+=(size_t)r;}return (long)done;}
int putchar(int c){char b=(char)c;return write(1,&b,1)==1?(unsigned char)b:-1;}
int puts(const char *s){size_t n=strlen(s);return write(1,s,n)==(long)n&&putchar('\n')>=0?0:-1;}
_Noreturn void exit(int n){sys(0,(uintptr_t)n,0,0);for(;;){}}
