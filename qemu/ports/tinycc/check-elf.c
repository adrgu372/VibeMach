/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "abi/native_elf.h"
int main(int argc,char **argv){
    int any=argc==3&&!strcmp(argv[2],"--any");if(argc!=2&&!any)return 2;
    FILE *f=fopen(argv[1],"rb");if(!f)return 2;
    if(fseek(f,0,SEEK_END)){fclose(f);return 2;}long n=ftell(f);rewind(f);
    if(n<=0||n>NM_EXT_FILE_MAX){fclose(f);return 2;}
    unsigned char *b=malloc(n);if(!b||fread(b,1,n,f)!=(size_t)n){fclose(f);free(b);return 2;}fclose(f);
    uint8_t perm[NM_EXT_PAGES];uint64_t entry;unsigned ext;
    int r=nm_elf_profile(b,n,perm,&entry,&ext);free(b);
    if(r||(!ext&&!any)){fprintf(stderr,"ELF rejected by VibeMach loader: %d\n",r);return 1;}
    printf("[ELF] PASS %s static executable: %ld bytes\n",ext?"extended":"legacy",n);return 0;
}
