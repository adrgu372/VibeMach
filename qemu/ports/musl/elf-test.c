/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "abi/native_elf.h"
#include "vfs.h"
static unsigned char *file(const char *p,size_t *n){FILE *f=fopen(p,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long len=ftell(f);assert(len>0);rewind(f);unsigned char *b=malloc((size_t)len);assert(b&&fread(b,1,(size_t)len,f)==(size_t)len);fclose(f);*n=len;return b;}
static void init(struct vf_fs *fs){const char *dirs[]={"/","/bin","/sbin","/etc","/dev"};for(unsigned i=0;i<5;i++)assert(vf_add(fs,dirs[i],VF_DIR,0,0)>=0);}
int main(int argc,char **argv){assert(argc==4);uint8_t perm[NM_PAGES];uint64_t entry;size_t n;unsigned count[2];
    for(int a=1;a<=2;a++){unsigned char *b=file(argv[a],&n);struct vf_fs fs={0};init(&fs);assert(!vf_archive(&fs,b,n));unsigned k=0;
        for(unsigned i=0;i<fs.count;i++){const struct vf_node *v=&fs.node[i];if(v->type==VF_REG&&v->size>=4&&!memcmp(v->data,"\177ELF",4)){assert(!nm_elf_plan(v->data,v->size,perm,&entry));k++;}}count[a-1]=k;free(b);}
    assert(count[1]==count[0]+1);printf("[HOST ELF] PASS all %u old and %u preview ELF files\n",count[0],count[1]);
    unsigned char *b=file(argv[3],&n);assert(!nm_elf_plan(b,n,perm,&entry));NmElf64Ehdr *e=(void*)b;NmElf64Phdr *p=(void*)(b+e->e_phoff);unsigned tls=0;
    for(unsigned i=0;i<e->e_phnum;i++)if(p[i].p_type==NM_PT_TLS){tls++;NmElf64Phdr saved=p[i];p[i].p_filesz=p[i].p_memsz+1;assert(nm_elf_plan(b,n,perm,&entry));p[i]=saved;p[i].p_align=3;assert(nm_elf_plan(b,n,perm,&entry));p[i]=saved;p[i].p_vaddr=NM_BASE;assert(nm_elf_plan(b,n,perm,&entry));p[i]=saved;p[i].p_type=NM_PT_INTERP;assert(nm_elf_plan(b,n,perm,&entry));p[i]=saved;}
    assert(tls==1);free(b);puts("[HOST ELF] PASS static TLS template and rejection of malformed TLS/dynamic interpreter");return 0;}
