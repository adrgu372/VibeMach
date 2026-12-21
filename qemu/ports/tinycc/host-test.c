/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "abi/native_elf.h"
#include "vm_pages.h"
static struct vp_slot slots[VP_SLOTS];
static void test(const char *path,unsigned expected,int large){
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0);rewind(f);
    unsigned char *b=malloc(n);assert(b&&fread(b,1,n,f)==(size_t)n);fclose(f);
    uint8_t perm[NM_EXT_PAGES]={0};uint64_t entry;unsigned ext;
    assert(!nm_elf_profile(b,n,perm,&entry,&ext)&&ext==expected);
    unsigned mapped=0;for(unsigned i=0;i<(ext?NM_EXT_PAGES:NM_PAGES);i++){mapped+=!!perm[i];assert((perm[i]&(NM_W|NM_X))!=(NM_W|NM_X));}
    if(large)assert(mapped>NM_PAGES);
    NmElf64Ehdr *e=(void*)b;NmElf64Phdr *p=(void*)(b+e->e_phoff);
    for(unsigned i=0;i<e->e_phnum;i++)if(p[i].p_type==NM_PT_LOAD&&p[i].p_memsz){unsigned flags=p[i].p_flags;p[i].p_flags=7;assert(nm_elf_profile(b,n,perm,&entry,&ext));p[i].p_flags=flags;if(expected){p[i].p_vaddr++;assert(nm_elf_profile(b,n,perm,&entry,&ext));p[i].p_vaddr--;}break;}
    printf("[ELF] PASS %s: %u pages, profile %u\n",path,mapped,expected);free(b);
}
int main(int argc,char **argv){
    assert(argc==5);test(argv[1],1,1);test(argv[2],1,0);test(argv[3],1,0);test(argv[4],0,0);
    unsigned first,count;assert(!vp_find_run(slots,8192,1,&first)&&first==64);
    assert(!vp_find_run(slots,64,0,&first)&&first==0);
    assert(!vp_range(VM_ANON_EXT_BASE,32UL*1024*1024,&first,&count)&&first==64&&count==8192);
    assert(vp_range(VM_ANON_BASE+63*4096,8192,&first,&count));assert(vp_range(VM_ANON_EXT_BASE+8191*4096,8192,&first,&count));
    slots[64+4096].perm=VM_PROT_NONE;assert(vp_find_run(slots,8192,1,&first));assert(!vp_find_run(slots,4096,1,&first)&&first==64);
    assert(vp_va(64)==VM_ANON_EXT_BASE);assert(vp_va(63)==VM_ANON_BASE+63*4096);
    puts("[VM] PASS extended ranges, fragmentation, guard, old ABI");return 0;
}
