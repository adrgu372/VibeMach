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
#define NM_PT_PHDR 6u
#define NM_PT_TLS 7u
#define NM_BASE 0x80000000ULL
#define NM_PG 4096u
#define NM_PAGES 64u
#define NM_IMAGE (NM_PAGES*NM_PG)
#define NM_STACK_TOP (NM_BASE+0x200000ULL)
#define NM_STACK_PAGES 4u
/* Keep the prior 0x81000000 image addresses and stack top valid.
 * The larger linker profile also uses eight MiB below the former base. */
#define NM_EXT_BASE 0x80800000ULL
#define NM_EXT_PAGES 5120u
#define NM_EXT_FILE_MAX (20u*1024u*1024u)
#define NM_EXT_IMAGE (NM_EXT_PAGES*NM_PG)
#define NM_EXT_STACK_TOP 0x82000000ULL
#define NM_EXT_STACK_PAGES 32u
#define NM_R 4u
#define NM_W 2u
#define NM_X 1u
/* This loader intentionally supports only static, fixed-address ELF64/AArch64.
 * No overlapping pages, W+X, dynamic linker, or relocations. */
static int nm_elf_plan_at(const void *src,size_t len,uint8_t *perm,uint64_t *entry,uint64_t base,unsigned pages) {
    uint64_t image=(uint64_t)pages*NM_PG;
    const uint8_t *b=src;
    if(len<sizeof(NmElf64Ehdr))return -1;
    const NmElf64Ehdr *e=src;
    if(b[0]!=0x7f||b[1]!='E'||b[2]!='L'||b[3]!='F'||b[4]!=2||b[5]!=1||b[6]!=1||
       e->e_type!=NM_ET_EXEC||e->e_machine!=NM_EM_AARCH64||e->e_version!=1||e->e_ehsize!=sizeof(*e)||
       e->e_phentsize!=sizeof(NmElf64Phdr)||!e->e_phnum||e->e_phnum>16||e->e_phoff%8||
       e->e_phoff>len||e->e_phnum>(len-e->e_phoff)/sizeof(NmElf64Phdr))return -2;
    for(unsigned i=0;i<pages;i++)perm[i]=0;
    const NmElf64Phdr *p=(const void *)(b+e->e_phoff);
    int found=0;
    for(unsigned i=0;i<e->e_phnum;i++){
        if(p[i].p_type==NM_PT_DYNAMIC||p[i].p_type==NM_PT_INTERP)return -3;
        if(p[i].p_type!=NM_PT_LOAD)continue;
        uint64_t va=p[i].p_vaddr, n=p[i].p_memsz, f=p[i].p_filesz, off=p[i].p_offset;
        unsigned flags=p[i].p_flags;
        if(!n){if(f)return -4;continue;}
        if(va<base||va-base>=image||n>image-(va-base)||
           (base==NM_BASE?(va%NM_PG||off%NM_PG):(va%NM_PG!=off%NM_PG))||f>n||off>len||f>len-off||!(flags&NM_R)||
           flags&~7u||((flags&(NM_W|NM_X))==(NM_W|NM_X)))return -4;
        unsigned first=(va-base)/NM_PG, last=(va-base+n-1)/NM_PG;
        for(unsigned j=first;j<=last;j++){if(perm[j])return -5;perm[j]=(uint8_t)flags;}
        if((flags&NM_X)&&e->e_entry>=va&&e->e_entry-va<f&&!(e->e_entry&3))found=1;
    }
    /* Static TLS is only a template: musl initializes TP and copies the
     * template in userspace. Never map a separate TLS segment or grant it
     * permissions. Require its file and memory ranges to belong to a LOAD. */
    unsigned tls_count=0, phdr_count=0;
    for(unsigned i=0;i<e->e_phnum;i++){
        const NmElf64Phdr *q=&p[i];
        if(q->p_type!=NM_PT_TLS&&q->p_type!=NM_PT_PHDR)continue;
        if(q->p_type==NM_PT_TLS){
            if(++tls_count>1||q->p_filesz>q->p_memsz||!q->p_align||q->p_align>NM_PG||
               (q->p_align&(q->p_align-1))||(q->p_vaddr%q->p_align))return -7;
        }else{
            if(++phdr_count>1||q->p_offset!=e->e_phoff||q->p_filesz!=(uint64_t)e->e_phnum*sizeof(*p)||q->p_memsz!=q->p_filesz)return -7;
        }
        if(q->p_offset>len||q->p_filesz>len-q->p_offset)return -7;
        int covered=0;
        for(unsigned j=0;j<e->e_phnum;j++){
            const NmElf64Phdr *l=&p[j];
            if(l->p_type!=NM_PT_LOAD||q->p_vaddr<l->p_vaddr)continue;
            uint64_t delta=q->p_vaddr-l->p_vaddr;
            if(delta>l->p_memsz||q->p_memsz>l->p_memsz-delta)continue;
            if(q->p_filesz&&(delta>l->p_filesz||q->p_filesz>l->p_filesz-delta||q->p_offset!=l->p_offset+delta))continue;
            if(q->p_type==NM_PT_TLS&&(l->p_flags&NM_X))continue;
            covered=1;break;
        }
        if(!covered)return -7;
    }
    if(!found)return -6;
    *entry=e->e_entry;return 0;
}
static int nm_elf_plan(const void *src,size_t len,uint8_t perm[NM_PAGES],uint64_t *entry) {
    return nm_elf_plan_at(src,len,perm,entry,NM_BASE,NM_PAGES);
}
/* An image lives wholly in one window; the old ABI stays unchanged. */
static int nm_elf_profile(const void *src,size_t len,uint8_t perm[NM_EXT_PAGES],uint64_t *entry,unsigned *extended){
    if(len<sizeof(NmElf64Ehdr))return -1;
    const NmElf64Ehdr *e=src;
    *extended=e->e_entry>=NM_EXT_BASE&&e->e_entry-NM_EXT_BASE<NM_EXT_IMAGE;
    return *extended?nm_elf_plan_at(src,len,perm,entry,NM_EXT_BASE,NM_EXT_PAGES):nm_elf_plan(src,len,perm,entry);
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
