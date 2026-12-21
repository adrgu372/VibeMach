/* SPDX-License-Identifier: GPL-3.0-only */
#define main tx_reference_main
#include "tx-test.c"
#undef main
#include "metadata.h"
static const char *path="/disk/private-mode";
static int create_private(void){return md_operation_mode(&t,&s,&v,&p,MD_CREATE,path,0,0,0,0600,1000);}
static int check(void){
    int n=vf_lookup(&v,path);if(n<0)return 0;
    struct ex_inode st;
    assert(!ex_inode_get(&s.fs,s.inode[n],&st));
    assert(st.mode==0100600&&st.uid==1000&&st.gid==1000&&st.size==0);
    return 1;
}
int main(int argc,char **argv){
    assert(argc==2);
    struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};unsigned char *original=malloc(SIZE);
    assert(i.p&&i.stable&&original);
    FILE *f=fopen(argv[1],"rb");assert(f&&fread(original,1,SIZE,f)==SIZE&&!fclose(f));
    memcpy(i.p,original,SIZE);memcpy(i.stable,original,SIZE);assert(!mount_image(&i));
    assert(!create_private()&&check());unsigned ops=i.ops;
    assert(!mount_image(&i)&&check());
    unsigned old=0,new=0;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i.p,original,SIZE);memcpy(i.stable,original,SIZE);i.ops=0;i.cut=cut;i.immediate=(int)mode;
        assert(!mount_image(&i));assert(create_private()==-5);
        memcpy(i.p,i.stable,SIZE);i.cut=0;memset(&s,0,sizeof(s));memset(&t,0,sizeof(t));
        s.cache.dev=(struct blockdev){.sectors=SIZE/512,.read_sector=rd,.ctx=&i,.write_sector=wr,.flush=fl};
        assert(tx_recover(&t,&s)>=0);assert(!mount_image(&i));
        if(check())new++;else old++;
    }
    assert(old&&new);
    if(!check())assert(!create_private());
    assert(!md_chmod(&t,&s,&v,&p,(unsigned)vf_lookup(&v,path),0400));assert(!mount_image(&i));
    struct ex_inode st;assert(!ex_inode_get(&s.fs,s.inode[vf_lookup(&v,path)],&st)&&st.mode==0100400&&st.uid==1000);
    printf("[HOST MODE] PASS 0600+uid/gid persisted atomically (%u crash cuts, %u absent, %u complete)\n",old+new,old,new);
    free(i.p);free(i.stable);free(original);return 0;
}
