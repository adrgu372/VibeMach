#define VM_RANGE_TEST_MAIN old_range_main
#include "range-test.c"
#undef VM_RANGE_TEST_MAIN
static void fill(const char *path,unsigned first,unsigned count){
    while(count){unsigned n=count>32?32:count;memset(data,0,MD_LIMIT);for(unsigned j=0;j<n;j++)data[2*j*TX_BS+17]=(unsigned char)((first+j)%251+1);
        assert(!wrange(path,2ull*first*TX_BS,n*2*TX_BS));first+=n;count-=n;}
}
static void check_extents(const char *path,unsigned n){
    struct ex_inode x=info(path);for(unsigned j=0;j<n;j++){unsigned char b[3];assert(!storage_read(&s,node(path),2ull*j*TX_BS+16,b,3));assert(!b[0]&&b[1]==j%251+1&&!b[2]);assert(!storage_read(&s,node(path),(2ull*j+1)*TX_BS,b,3)&&!b[0]&&!b[1]&&!b[2]);}
    assert(x.size>=((uint64_t)n*2-1)*TX_BS+18);
}
static unsigned crash_name(struct image *i,unsigned op,const char *path,const char *dest){
    unsigned char *old=malloc(SIZE),*final=malloc(SIZE);assert(old&&final);memcpy(old,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    assert(!md_operation(&t,&s,&v,&p,op,path,dest,0,0));unsigned ops=i->ops;memcpy(final,i->p,SIZE);unsigned a=0,b=0;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,old,SIZE);memcpy(i->stable,old,SIZE);i->cut=cut;i->ops=0;i->immediate=mode;assert(!mount_image(i));assert(md_operation(&t,&s,&v,&p,op,path,dest,0,0)==-5&&t.failed);
        memcpy(i->p,i->stable,SIZE);i->cut=0;assert(replay(i)>=0);assert(!mount_image(i));const unsigned char *expect;
        if(!memcmp(i->p,old,j*TX_BS)){expect=old;a++;}else{expect=final;b++;}assert(!memcmp(i->p,expect,j*TX_BS)&&!memcmp(i->p+(j+jl)*TX_BS,expect+(j+jl)*TX_BS,SIZE-(j+jl)*TX_BS));
    }
    assert(a&&b);memcpy(i->p,final,SIZE);memcpy(i->stable,final,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));free(old);free(final);printf("[LINK] PASS op %u: %u crash cuts (%u old, %u new)\n",op,ops*2,a,b);fflush(stdout);return ops*2;
}
int main(int argc,char **argv){
    assert(argc==3);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));unsigned initial=s.fs.free_blocks;
    const char *path="/disk/tree",*alias="/disk/tree-link",*copy="/disk/tree-copy";
    make(path);fill(path,0,340);struct ex_inode x=info(path);assert(le16(x.extent+6)==1&&le16(x.extent+2)==1);
    data[0]=(unsigned char)(340%251+1);unsigned cuts=crash_range(&i,path,2ull*340*TX_BS+17,1,0);assert(!resize(path,2ull*341*TX_BS));x=info(path);assert(le16(x.extent+6)==1&&le16(x.extent+2)==2);
    fill(path,341,509);x=info(path);assert(le16(x.extent+6)==1&&le16(x.extent+2)==4);
    data[0]=(unsigned char)(850%251+1);cuts+=crash_range(&i,path,2ull*850*TX_BS+17,1,0);assert(!resize(path,2ull*851*TX_BS));x=info(path);assert(le16(x.extent+6)==2);fill(path,851,49);assert(!mount_image(&i));check_extents(path,900);
    /* Insertion before first leaf key, and removing one entry in the middle.
     * Restore the original pattern before exporting the independent fixture. */
    data[0]='X';assert(!wrange(path,TX_BS+19,1));assert(!storage_read(&s,node(path),TX_BS+19,got,1)&&got[0]=='X');memset(data,0,TX_BS);assert(!wrange(path,TX_BS,TX_BS));
    assert(!md_copy_stream(&t,&s,&v,&p,node(path),copy,data));check_extents(copy,900);assert(!resize(copy,2ull*3*TX_BS));x=info(copy);assert(le16(x.extent+6)==0&&x.sectors==3*8);check_extents(copy,3);remove_file(copy);
    puts("[TREE] PASS 900 sparse extents, depth 2, both split boundaries, copy, insertion, deletion and root collapse");fflush(stdout);
    assert(md_operation(&t,&s,&v,&p,MD_LINK,"/disk/hello.txt",alias,0,0)==-30); /* protected source must fail */
    cuts+=crash_name(&i,MD_LINK,path,alias);x=info(path);assert(x.links==2&&s.inode[node(path)]==s.inode[node(alias)]&&v.node[node(alias)].size==x.size);
    const char *third="/disk/alias3";assert(!md_operation(&t,&s,&v,&p,MD_LINK,alias,third,0,0));assert(info(third).links==3);
    data[0]='Z';uint64_t off=2ull*900*TX_BS+17;assert(!wrange(alias,off,1));assert(v.node[node(path)].size==off+1&&v.node[node(third)].size==off+1);assert(!storage_read(&s,node(path),off,got,1)&&got[0]=='Z');
    assert(!resize(third,2ull*900*TX_BS));assert(v.node[node(path)].size==2ull*900*TX_BS&&v.node[node(alias)].size==2ull*900*TX_BS);
    cuts+=crash_name(&i,MD_UNLINK,third,0);assert(info(path).links==2);assert(!mount_image(&i));check_extents(alias,900);save(argv[2],"tree-links.ext4",i.p);
    unsigned before=s.fs.free_blocks;remove_file(path);assert(info(alias).links==1&&s.fs.free_blocks==before);check_extents(alias,900);remove_file(alias);assert(!mount_image(&i)&&s.fs.free_blocks==initial);save(argv[2],"tree-clean.ext4",i.p);
    printf("[TREE/LINK] PASS %u crash cuts, aliases share inode and size, final-link reclamation\n",cuts);free(i.p);free(i.stable);return 0;
}
