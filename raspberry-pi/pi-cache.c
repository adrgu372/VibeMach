/* EL2 identity mappings for Cortex-A53, CPU0 only. Normal noncacheable RAM
 * includes every DMA buffer, stack and framebuffer. Only readonly text/rodata
 * and the private CPU compositor tile have write-back memory attributes. No
 * GPU bus alias is mapped as a CPU address. Safe build skips this routine. */
#include "pi.h"
#ifndef PI_FAST_MMU
#define PI_FAST_MMU 0
#endif
#define PGSZ 4096ull
#define BLKSZ 0x200000ull
#define AF (1ull<<10)
#define SH_IN (3ull<<8)
#define SH_OUT (2ull<<8)
#define XN (1ull<<54)
#define RO (1ull<<7)
#define ATTR_NC (AF|SH_IN|(1ull<<2)|XN)
#define ATTR_WB (AF|SH_IN|(2ull<<2))
#define ATTR_DEV (AF|SH_OUT|XN)
extern char __text_start[],__text_end[],__ui_start[],__ui_end[];
static uint64_t l1[512] __attribute__((aligned(4096)));
static uint64_t l2[512] __attribute__((aligned(4096)));
static uint64_t local[512] __attribute__((aligned(4096)));
static uint64_t l3[2][512] __attribute__((aligned(4096)));
int pi_cache_active;
static int tables(void){
 uintptr_t ts=(uintptr_t)__text_start,te=(uintptr_t)__text_end,us=(uintptr_t)__ui_start,ue=(uintptr_t)__ui_end;
 if(ts>=te||us>=ue||te>us||ue>0x20000000u||((ts|te|us|ue)&4095u)||
    ts/BLKSZ!=(te-1)/BLKSZ||us/BLKSZ!=(ue-1)/BLKSZ||ts/BLKSZ==us/BLKSZ)return -2;
 l1[0]=(uintptr_t)l2|3;l1[1]=(uintptr_t)local|3;
 for(unsigned i=0;i<512;i++){
   uint64_t a=i*BLKSZ;
   if(a<0x20000000u)l2[i]=a|ATTR_NC|1;
   else if(a>=0x3f000000u)l2[i]=a|ATTR_DEV|1;
 }
 local[0]=0x40000000ull|ATTR_DEV|1;
 for(unsigned k=0;k<2;k++){
   uintptr_t begin=k?us:ts,end=k?ue:te,base=begin&~(BLKSZ-1);
   for(unsigned i=0;i<512;i++){
     uint64_t a=base+i*PGSZ;
     uint64_t attr=(a>=begin&&a<end)?(ATTR_WB|(k?XN:RO)):ATTR_NC;
     l3[k][i]=a|attr|3;
   }
   l2[base/BLKSZ]=(uintptr_t)l3[k]|3;
 }
 return 0;
}
int pi_cache_enable(void){
#if PI_FAST_MMU
 uint64_t el,ctl,hcr;
 asm volatile("mrs %0,CurrentEL":"=r"(el));if(el!=8)return -1;
 asm volatile("mrs %0,sctlr_el2":"=r"(ctl));asm volatile("mrs %0,hcr_el2":"=r"(hcr));
 if((ctl&5)||(hcr&(1ull<<34)))return -1;
 int rc=tables();if(rc)return rc;
 /* Initial firmware state has M=C=0. Only invalidate the private, newly
  * initialized tile and immutable code ranges before enabling the caches. */
 for(uintptr_t a=(uintptr_t)__text_start;a<(uintptr_t)__text_end;a+=64)asm volatile("dc ivac,%0"::"r"(a):"memory");
 for(uintptr_t a=(uintptr_t)__ui_start;a<(uintptr_t)__ui_end;a+=64)asm volatile("dc ivac,%0"::"r"(a):"memory");
 asm volatile("dsb sy; ic iallu; dsb sy; isb":::"memory");
 /* 32-bit VA/PA, 4KiB pages, noncacheable translation table walks.
  * TCR_EL2 RES1 bits 31 and 23; SH0 inner-shareable. */
 uint64_t mair=0xff4400ull,tcr=0x80803020ull,ttbr=(uintptr_t)l1;
 asm volatile("msr mair_el2,%0; msr tcr_el2,%1; msr ttbr0_el2,%2; isb; tlbi alle2; dsb sy; isb"::"r"(mair),"r"(tcr),"r"(ttbr):"memory");
 ctl|=1ull|4ull|(1ull<<12);
 asm volatile("msr sctlr_el2,%0; isb"::"r"(ctl):"memory");
 pi_cache_active=1;return 0;
#else
 return 1;
#endif
}
