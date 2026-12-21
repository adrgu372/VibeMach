/* SPDX-License-Identifier: GPL-3.0-only */
#include "bridge.h"
#include "abi/native_elf.h"
#ifndef VM_MUSL_IMAGE_BASE
#define VM_MUSL_IMAGE_BASE NM_BASE
#endif
#define PTR(p) ((long)(uintptr_t)(p))
#define S(n,a,b,c,d,e,f) __vibe_musl_syscall(n,a,b,c,d,e,f)
extern int main(int,char **,char **);
extern int __libc_start_main(int (*)(int,char **,char **),int,char **,void (*)(void),void (*)(void),void (*)(void));
static uintptr_t startup[80];
static unsigned char entropy[16];
static void die(void){const char msg[]="musl startup failed\n";S(64,2,PTR(msg),sizeof msg-1,0,0,0);S(93,127,0,0,0,0,0);for(;;){}}
void vm_musl_start(uintptr_t *sp){
    unsigned n=0;uintptr_t argc=*sp++;if(argc>16)die();startup[n++]=argc;
    for(unsigned i=0;i<argc;i++)startup[n++]=*sp++;
    if(*sp++)die();startup[n++]=0;
    unsigned envc=0;while(*sp){if(envc++>=16)die();startup[n++]=*sp++;}startup[n++]=0;
    const NmElf64Ehdr *e=(const void *)(uintptr_t)VM_MUSL_IMAGE_BASE;
    if(e->e_ident[0]!=0x7f||e->e_phentsize!=56||e->e_phnum>16)die();
    unsigned filled=0;struct vm_musl_timespec wait={0,20000000};
    for(unsigned tries=0;tries<200&&filled<sizeof entropy;tries++){
        long r=S(278,PTR(entropy+filled),sizeof entropy-filled,0,0,0,0);
        if(r>0&&r<=(long)(sizeof entropy-filled))filled+=(unsigned)r;
        else if(r==-11||!r)S(101,PTR(&wait),0,0,0,0,0);else die();
    }if(filled!=sizeof entropy)die();
#define AUX(k,v) do{startup[n++]=(k);startup[n++]=(uintptr_t)(v);}while(0)
    AUX(3,VM_MUSL_IMAGE_BASE+e->e_phoff);AUX(4,e->e_phentsize);AUX(5,e->e_phnum);
    AUX(6,NM_PG);AUX(9,e->e_entry);AUX(25,entropy);AUX(31,argc?startup[1]:0);AUX(0,0);
#undef AUX
    __libc_start_main(main,(int)argc,(char **)(startup+1),0,0,0);die();
}
