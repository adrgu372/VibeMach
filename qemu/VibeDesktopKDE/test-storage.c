/* SPDX-License-Identifier: GPL-3.0-only
 * Exercise the file-manager mutation ABI's native storage engine on a real
 * EXT4 image, not the UI mock. All modifications stay in a private RAM copy. */
#define main old_tx_main
#include "../native/services-qemu/tx-test.c"
#undef main
#include "metadata.h"
int main(int argc,char **argv){
    assert(argc==2);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};
    assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));
    unsigned initial=s.fs.free_blocks;
    const unsigned char data[]="Hello from VibeFiles\n";
    const char *d="/disk/Desktop-test",*a="/disk/Desktop-test/hello.txt",*b="/disk/copied.txt",*c="/disk/renamed.txt";
    assert(!md_operation(&t,&s,&v,&p,MD_MKDIR,d,0,0,0));
    assert(!md_operation(&t,&s,&v,&p,MD_CREATE,a,0,data,sizeof(data)-1));
    assert(md_operation(&t,&s,&v,&p,MD_RMDIR,d,0,0,0)==-39);
    assert(md_operation(&t,&s,&v,&p,MD_CREATE,a,0,data,sizeof(data)-1)==-17);
    assert(!md_operation(&t,&s,&v,&p,MD_COPY,a,b,data,sizeof(data)-1));
    assert(!md_operation(&t,&s,&v,&p,MD_RENAME,b,c,0,0));
    assert(!mount_image(&i));assert(vf_lookup(&v,b)<0);assert(!check_file(a,(const char*)data));assert(!check_file(c,(const char*)data));
    const char *cfg="/disk/.desktop.cfg";const unsigned char pref[]={ '1','2','0','0',65,'\n' },changed[]={ '0','1','1','1',42,'\n' };unsigned char out[6];
    assert(!md_operation(&t,&s,&v,&p,MD_CREATE,cfg,0,pref,sizeof(pref)));assert(!md_operation(&t,&s,&v,&p,MD_REPLACE,cfg,0,changed,sizeof(changed)));assert(!mount_image(&i));int n=vf_lookup(&v,cfg);assert(n>=0&&v.node[n].size==6&&!storage_read(&s,n,0,out,sizeof(out))&&!memcmp(out,changed,sizeof(out)));
    assert(!md_operation(&t,&s,&v,&p,MD_UNLINK,a,0,0,0));assert(!md_operation(&t,&s,&v,&p,MD_UNLINK,c,0,0,0));assert(!md_operation(&t,&s,&v,&p,MD_UNLINK,cfg,0,0,0));assert(!md_operation(&t,&s,&v,&p,MD_RMDIR,d,0,0,0));assert(!mount_image(&i)&&vf_lookup(&v,d)<0&&s.fs.free_blocks==initial);
    puts("[VIBEFILES] PASS mkdir, create, duplicate refusal, copy, rename, nonempty delete refusal, remove, preferences create/replace, remount and block accounting on EXT4 image");free(i.p);free(i.stable);return 0;
}
