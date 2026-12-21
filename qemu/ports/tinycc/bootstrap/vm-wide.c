/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stdio.h>
static long sys(unsigned n,uintptr_t a,uintptr_t b,uintptr_t c){
    register uintptr_t x0 __asm__("x0")=a,x1 __asm__("x1")=b,x2 __asm__("x2")=c,x8 __asm__("x8")=n;
    __asm__ volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory","cc");return (long)x0;
}
#define P 4096UL
#define ARENA (32UL*1024*1024)
#define SPAN (4UL*1024*1024)
#define CHECK(x,n) do { if(!(x)) return (n); } while(0)
int main(void){
    volatile unsigned char stack[48*1024];
    for(unsigned i=0;i<sizeof stack;i+=P)stack[i]=(unsigned char)(i/P+1);
    for(unsigned i=0;i<sizeof stack;i+=P)CHECK(stack[i]==i/P+1,10);
    long a=sys(96,ARENA,8,0);CHECK(a==0x82000000,11);
    CHECK(sys(145,a,P,1)==-14,12);
    CHECK(!sys(22,a+P,SPAN,6),13);
    CHECK(!sys(145,a+P,SPAN,1),14);
    volatile unsigned char *v=(void *)(a+P);
    for(unsigned long i=0;i<SPAN;i+=P){CHECK(!v[i],15);v[i]=(unsigned char)(i/P+17);}
    for(unsigned long i=0;i<SPAN;i+=P)CHECK(v[i]==(unsigned char)(i/P+17),16);
    CHECK(!sys(22,a+P,SPAN,4),17);
    CHECK(sys(145,a+P,P,1)==-14,18);
    CHECK(!sys(145,a+P,SPAN,0),19);
    CHECK(!sys(21,a,ARENA,0),20);
    CHECK(sys(145,a+P,P,0)==-14,21);
    long b=sys(96,SPAN,6,0);CHECK(b==a,22);
    v=(void *)b;
    for(unsigned long i=0;i<SPAN;i+=P)CHECK(!v[i],23);
    CHECK(!sys(21,b,SPAN,0),24);
    puts("EXTENDED VM PASS");return 0;
}
