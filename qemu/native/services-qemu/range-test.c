#define main tx_test_original_main
#include "tx-test.c"
#undef main
#include "range-write.h"
static unsigned char data[MD_LIMIT],got[MD_LIMIT];
static unsigned node(const char *path){int n=vf_lookup(&v,path);assert(n>=0);return (unsigned)n;}
static void make(const char *path){assert(!md_operation(&t,&s,&v,&p,MD_CREATE,path,0,0,0));}
static void remove_file(const char *path){assert(!md_operation(&t,&s,&v,&p,MD_UNLINK,path,0,0,0));}
static int wrange(const char *path,uint64_t off,unsigned n){return md_write_range(&t,&s,&v,&p,node(path),off,data,n);}
static int resize(const char *path,uint64_t size){return md_resize(&t,&s,&v,&p,node(path),size);}
static void same(const char *path,uint64_t off,unsigned n){assert(!storage_read(&s,node(path),off,got,n)&&!memcmp(got,data,n));}
static struct ex_inode info(const char *path){struct ex_inode x;assert(!ex_inode_get(&s.fs,s.inode[node(path)],&x));assert(x.size==v.node[node(path)].size);return x;}
static void pattern(unsigned k){for(unsigned j=0;j<sizeof(data);j++)data[j]=(unsigned char)((j+k)%251);}
static int replay(struct image *i){memset(&s,0,sizeof(s));memset(&t,0,sizeof(t));s.cache.dev=(struct blockdev){.sectors=SIZE/512,.read_sector=rd,.ctx=i,.write_sector=wr,.flush=fl};return tx_recover(&t,&s);}
static unsigned crash_range(struct image *i,const char *path,uint64_t off,unsigned n,int truncating){
    unsigned char *original=malloc(SIZE),*final=malloc(SIZE);assert(original&&final);memcpy(original,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    int rc=truncating?resize(path,off):wrange(path,off,n);assert(!rc);unsigned ops=i->ops;memcpy(final,i->p,SIZE);
    unsigned old=0,new=0;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,original,SIZE);memcpy(i->stable,original,SIZE);i->ops=0;i->cut=cut;i->immediate=mode;assert(!mount_image(i));
        rc=truncating?resize(path,off):wrange(path,off,n);assert(rc==-5&&t.failed&&p.failed);
        memcpy(i->p,i->stable,SIZE);i->cut=0;assert(replay(i)>=0);assert(!mount_image(i));
        unsigned char *expect;if(!memcmp(i->p,original,j*TX_BS)){expect=original;old++;}else{expect=final;new++;}
        assert(!memcmp(i->p,expect,j*TX_BS));assert(!memcmp(i->p+(j+jl)*TX_BS,expect+(j+jl)*TX_BS,SIZE-(j+jl)*TX_BS));
    }
    assert(old&&new);memcpy(i->p,final,SIZE);memcpy(i->stable,final,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));free(original);free(final);
    printf("[RANGE] PASS %s: %u crash cuts (%u old, %u new)\n",truncating?"truncate":"write",ops*2,old,new);fflush(stdout);return ops*2;
}
#ifndef VM_RANGE_TEST_MAIN
#define VM_RANGE_TEST_MAIN main
#endif
int VM_RANGE_TEST_MAIN(int argc,char **argv){
    assert(argc==3);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));unsigned initial=s.fs.free_blocks;
    const char *dense="/disk/dense",*sparse="/disk/huge",*copy="/disk/copy";
    make(dense);for(unsigned k=0;k<5;k++){pattern(k);assert(!wrange(dense,(uint64_t)k*MD_LIMIT,MD_LIMIT));}
    assert(info(dense).size==5ull*MD_LIMIT&&info(dense).sectors>=5*MD_LIMIT/512);
    assert(!mount_image(&i));for(unsigned k=0;k<5;k++){pattern(k);same(dense,(uint64_t)k*MD_LIMIT,MD_LIMIT);}
    /* In-place overwrite crosses two physical blocks without disturbing neighbours. */
    unsigned char left,right;assert(!storage_read(&s,node(dense),MD_LIMIT-3,&left,1));assert(!storage_read(&s,node(dense),MD_LIMIT+2,&right,1));memcpy(data,"ABCD",4);assert(!wrange(dense,MD_LIMIT-2,4));same(dense,MD_LIMIT-2,4);assert(!storage_read(&s,node(dense),MD_LIMIT-3,got,1)&&got[0]==left);assert(!storage_read(&s,node(dense),MD_LIMIT+2,got,1)&&got[0]==right);
    assert(!md_copy_stream(&t,&s,&v,&p,node(dense),copy,data));assert(info(copy).size==info(dense).size);for(unsigned k=0;k<5;k++){assert(!storage_read(&s,node(dense),(uint64_t)k*MD_LIMIT,data,MD_LIMIT));same(copy,(uint64_t)k*MD_LIMIT,MD_LIMIT);}
    remove_file(copy);assert(!resize(dense,MD_LIMIT+13));assert(!resize(dense,2ull*MD_LIMIT));memset(data,0,MD_LIMIT-13);same(dense,MD_LIMIT+13,MD_LIMIT-13);assert(!resize(dense,5ull*MD_LIMIT));
    /* Check 64-bit offset, maximum logical block, holes and sparse copy without
     * allocating memory or looping in proportion to the logical file size. */
    make(sparse);assert(!resize(sparse,VM_EXT4_FILE_MAX));assert(info(sparse).sectors==0);assert(!mount_image(&i));assert(info(sparse).size==VM_EXT4_FILE_MAX);
    uint64_t high=(1ull<<32)+123;memcpy(data,"hello",5);assert(!wrange(sparse,high,5));same(sparse,high,5);
    data[0]='Z';assert(!wrange(sparse,VM_EXT4_FILE_MAX-1,1));same(sparse,VM_EXT4_FILE_MAX-1,1);assert(info(sparse).sectors==16);
    assert(wrange(sparse,VM_EXT4_FILE_MAX,1)==-27);assert(resize(sparse,VM_EXT4_FILE_MAX+1)==-27);
    struct vf_table table={0};int fd=vf_open_mode(&v,&table,sparse,VF_READ|VF_WRITE,node(sparse));assert(fd>=0);assert(vf_seek_limit(&v,&table,fd,-1,2,VM_EXT4_FILE_MAX)==(int64_t)VM_EXT4_FILE_MAX-1);assert(vf_seek_limit(&v,&table,fd,INT64_MAX,1,VM_EXT4_FILE_MAX)==-22);assert(vf_seek_limit(&v,&table,fd,INT64_MIN,1,VM_EXT4_FILE_MAX)==-22);assert(vf_seek_limit(&v,&table,fd,1,1,VM_EXT4_FILE_MAX)==(int64_t)VM_EXT4_FILE_MAX);assert(!vf_available(&v.node[node(sparse)],&table.fd[fd],4));
    assert(!md_copy_stream(&t,&s,&v,&p,node(sparse),copy,data));assert(info(copy).size==VM_EXT4_FILE_MAX&&info(copy).sectors==16);data[0]='Z';same(copy,VM_EXT4_FILE_MAX-1,1);memcpy(data,"hello",5);same(copy,high,5);remove_file(copy);
    /* Force inline -> leaf with sparse runs, then split and erase a run. */
    for(unsigned k=0;k<6;k++){data[0]=(unsigned char)(k+1);assert(!wrange(sparse,2ull*k*TX_BS,1));}
    assert(le16(info(sparse).extent+6)==1&&info(sparse).sectors==9*8);memset(data,0,TX_BS);assert(!wrange(sparse,4ull*TX_BS,TX_BS));assert(info(sparse).sectors==8*8);
    /* Persist an independent fixture with one high file, and one dense file
     * restored to 1.25 MiB, for libext2fs and external e2fsck. */
    for(unsigned k=0;k<5;k++){pattern(k);assert(!wrange(dense,(uint64_t)k*MD_LIMIT,MD_LIMIT));}assert(!mount_image(&i));save(argv[2],"range-large.ext4",i.p);
    puts("[RANGE] PASS 1.25 MiB streaming, overwrite, copy, truncation, 64-bit seek, maximum sparse size and high-block data");fflush(stdout);
    memcpy(data,"crash-range",11);unsigned cuts=crash_range(&i,sparse,high+TX_BS,11,0);cuts+=crash_range(&i,sparse,high+2,0,1);assert(info(sparse).size==high+2);memcpy(data,"he",2);same(sparse,high,2);assert(!resize(sparse,high+5));memcpy(data,"he\0\0\0",5);same(sparse,high,5);
    remove_file(sparse);remove_file(dense);assert(s.fs.free_blocks==initial);assert(!mount_image(&i));save(argv[2],"range-clean.ext4",i.p);
    printf("[RANGE] PASS %u crash cuts and complete allocation reclamation\n",cuts);free(i.p);free(i.stable);return 0;
}
