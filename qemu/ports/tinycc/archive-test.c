/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "vfs.h"
#include "abi/native_elf.h"
static struct vf_fs fs;
int main(int argc,char **argv){
    assert(argc==2 || argc==3);FILE *f=fopen(argv[1],"rb");assert(f);assert(!fseek(f,0,SEEK_END));long n=ftell(f);assert(n>0);rewind(f);unsigned char *b=malloc(n);assert(b&&fread(b,1,n,f)==(size_t)n);fclose(f);
    const char *dirs[]={"/","/bin","/sbin","/etc","/dev","/usr","/usr/bin","/usr/lib","/usr/include","/usr/include/vibecc"};
    for(unsigned i=0;i<sizeof dirs/sizeof *dirs;i++)assert(vf_add(&fs,dirs[i],VF_DIR,0,0)>=0);
    assert(!vf_archive(&fs,b,n));unsigned old=0,new=0;
    for(unsigned i=0;i<fs.count;i++){
        struct vf_node *v=&fs.node[i];if(v->type!=VF_REG||v->size<64||v->data[0]!=0x7f||v->data[1]!='E'||v->data[2]!='L'||v->data[3]!='F')continue;
        const NmElf64Ehdr *e=(const void*)v->data;if(e->e_type!=NM_ET_EXEC)continue;
        uint8_t perm[NM_EXT_PAGES];uint64_t entry;unsigned ext;assert(!nm_elf_profile(v->data,v->size,perm,&entry,&ext));if(ext)new++;else old++;
    }
    if(argc==3){assert(old==14&&new>=4);int idx=vf_lookup(&fs,"/bin/vibepkg");assert(idx>=0);const NmElf64Ehdr *pkg=(const void*)fs.node[idx].data;assert(pkg->e_entry>=NM_EXT_BASE&&pkg->e_entry<NM_EXT_BASE+NM_EXT_IMAGE);assert(vf_lookup(&fs,"/etc/legacy.vpkg")>=0);}else assert(old>=15&&new>=3);assert(vf_lookup(&fs,"/usr/lib/vibecc-crt.o")>=0);assert(vf_lookup(&fs,"/usr/include/vibecc/stdio.h")>=0);
    printf("[ARCHIVE] PASS %u VFS nodes, %u legacy and %u extended ELF executables\n",fs.count,old,new);free(b);return 0;
}
