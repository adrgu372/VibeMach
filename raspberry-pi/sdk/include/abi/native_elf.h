#ifndef NATIVE_ELF_H
#define NATIVE_ELF_H
#include <stdint.h>
#include <stddef.h>
/* Minimal ELF64 wire declarations, independent of host C library headers. */
typedef struct {
    uint8_t e_ident[16]; uint16_t e_type,e_machine; uint32_t e_version;
    uint64_t e_entry,e_phoff,e_shoff; uint32_t e_flags;
    uint16_t e_ehsize,e_phentsize,e_phnum,e_shentsize,e_shnum,e_shstrndx;
} NmElf64Ehdr;
typedef struct {
    uint32_t p_type,p_flags;
    uint64_t p_offset,p_vaddr,p_paddr,p_filesz,p_memsz,p_align;
} NmElf64Phdr;
_Static_assert(sizeof(NmElf64Ehdr)==64,"ELF64 header layout");
_Static_assert(sizeof(NmElf64Phdr)==56,"ELF64 segment layout");
#define NM_ET_EXEC 2u
#define NM_EM_AARCH64 183u
#define NM_PT_LOAD 1u
#define NM_PT_DYNAMIC 2u
#define NM_PT_INTERP 3u
#define NM_BASE 0x80000000ULL
#define NM_PG 4096u
#define NM_PAGES 64u
#define NM_IMAGE (NM_PAGES*NM_PG)
#define NM_STACK_TOP (NM_BASE+0x200000ULL)
#define NM_STACK_PAGES 4u
#define NM_R 4u
#define NM_W 2u
#define NM_X 1u
/* This loader intentionally supports only static, fixed-address ELF64/AArch64.
 * No overlapping pages, W+X, dynamic linker, or relocations. */
static int nm_elf_plan(const void *src,size_t len,uint8_t perm[NM_PAGES],uint64_t *entry) {
    const uint8_t *b=src;
    if(len<sizeof(NmElf64Ehdr))return -1;
    const NmElf64Ehdr *e=src;
    if(b[0]!=0x7f||b[1]!='E'||b[2]!='L'||b[3]!='F'||b[4]!=2||b[5]!=1||b[6]!=1||
       e->e_type!=NM_ET_EXEC||e->e_machine!=NM_EM_AARCH64||e->e_version!=1||e->e_ehsize!=sizeof(*e)||
       e->e_phentsize!=sizeof(NmElf64Phdr)||!e->e_phnum||e->e_phnum>16||e->e_phoff%8||
       e->e_phoff>len||e->e_phnum>(len-e->e_phoff)/sizeof(NmElf64Phdr))return -2;
    for(unsigned i=0;i<NM_PAGES;i++)perm[i]=0;
    const NmElf64Phdr *p=(const void *)(b+e->e_phoff);
    int found=0;
    for(unsigned i=0;i<e->e_phnum;i++){
        if(p[i].p_type==NM_PT_DYNAMIC||p[i].p_type==NM_PT_INTERP||p[i].p_type==7)return -3;
        if(p[i].p_type!=NM_PT_LOAD)continue;
        uint64_t va=p[i].p_vaddr, n=p[i].p_memsz, f=p[i].p_filesz, off=p[i].p_offset;
        unsigned flags=p[i].p_flags;
        if(!n){if(f)return -4;continue;}
        if(va<NM_BASE||va-NM_BASE>=NM_IMAGE||n>NM_IMAGE-(va-NM_BASE)||
           va%NM_PG||off%NM_PG||f>n||off>len||f>len-off||!(flags&NM_R)||
           flags&~7u||((flags&(NM_W|NM_X))==(NM_W|NM_X)))return -4;
        unsigned first=(va-NM_BASE)/NM_PG, last=(va-NM_BASE+n-1)/NM_PG;
        for(unsigned j=first;j<=last;j++){if(perm[j])return -5;perm[j]=(uint8_t)flags;}
        if((flags&NM_X)&&e->e_entry>=va&&e->e_entry-va<f&&!(e->e_entry&3))found=1;
    }
    if(!found)return -6;
    *entry=e->e_entry;return 0;
}
static int nm_user_range(const uint8_t perm[NM_PAGES],uint64_t addr,size_t len,int write){
    if(!len)return 1;
    if(addr>=NM_STACK_TOP-NM_STACK_PAGES*NM_PG&&addr<NM_STACK_TOP)
        return len<=NM_STACK_TOP-addr;
    if(addr<NM_BASE||addr-NM_BASE>=NM_IMAGE||len>NM_IMAGE-(addr-NM_BASE))return 0;
    unsigned first=(addr-NM_BASE)/NM_PG,last=(addr-NM_BASE+len-1)/NM_PG;
    for(unsigned i=first;i<=last;i++)if(!(perm[i]&NM_R)||(write&&!(perm[i]&NM_W)))return 0;
    return 1;
}
#endif
