#define main old_test_main
#include "tx-test.c"
#undef main
#include "metadata.h"
#define BASELINE_LIMIT (16u * 1024u)
static unsigned char payload[MD_LIMIT],got[MD_LIMIT];
static void connect(struct image *i){memset(&s,0,sizeof(s));memset(&t,0,sizeof(t));s.cache.dev=(struct blockdev){.sectors=SIZE/512,.read_sector=rd,.ctx=i,.write_sector=wr,.flush=fl};}
static int recover(struct image *i){connect(i);return tx_recover(&t,&s);}
static int operation(unsigned op,const char *a,const char *b,unsigned n){return md_operation(&t,&s,&v,&p,op,a,b,payload,n);}
static void verify(const char *path,unsigned n){int idx=vf_lookup(&v,path);assert(idx>=0&&v.node[idx].size==n);assert(!storage_read(&s,idx,0,got,n)&&!memcmp(got,payload,n));}
static void same_home(struct image *i,const unsigned char *expect,unsigned j,unsigned jl){assert(!memcmp(i->p,expect,j*4096));assert(!memcmp(i->p+(j+jl)*4096,expect+(j+jl)*4096,SIZE-(j+jl)*4096));}
static unsigned crash_op(struct image *i,unsigned op,const char *a,const char *b,unsigned len){
    unsigned char *original=malloc(SIZE),*final=malloc(SIZE);assert(original&&final);memcpy(original,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=0;i->ops=0;i->immediate=0;assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    unsigned cursor=len>BASELINE_LIMIT?t.first+40:t.first;
    t.cursor=cursor;
    int rc=operation(op,a,b,len);if(rc)fprintf(stderr,"operation %u %s: %d\n",op,a,rc);assert(!rc);unsigned ops=i->ops;memcpy(final,i->p,SIZE);
    unsigned old=0,new=0;for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,original,SIZE);memcpy(i->stable,original,SIZE);i->ops=0;i->cut=cut;i->immediate=mode;assert(!mount_image(i));t.cursor=cursor;assert(operation(op,a,b,len)==-5);assert(t.failed&&p.failed);
        memcpy(i->p,i->stable,SIZE);i->cut=0;int rr=recover(i);if(rr<0)fprintf(stderr,"recovery op=%u mode=%u cut=%u rc=%d\n",op,mode,cut,rr);assert(rr>=0);assert(!mount_image(i));
        if(!memcmp(i->p,original,j*4096)){same_home(i,original,j,jl);old++;}else{same_home(i,final,j,jl);new++;}
        assert(recover(i)==0); /* idempotent on clean journal */
    }
    assert(old&&new);memcpy(i->p,final,SIZE);memcpy(i->stable,final,SIZE);i->ops=i->cut=i->immediate=0;assert(!mount_image(i));free(original);free(final);printf("[META] PASS op=%u %s: %u crash cuts (%u old, %u new)\n",op,a,ops*2,old,new);fflush(stdout);return ops*2;
}
static unsigned recover_crash(struct image *i,const char *path){FILE *f=fopen(path,"rb");assert(f&&fread(i->p,1,SIZE,f)==SIZE&&!fclose(f));unsigned char *original=malloc(SIZE),*final=malloc(SIZE);assert(original&&final);memcpy(original,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->ops=i->cut=i->immediate=0;assert(recover(i)==2);unsigned ops=i->ops;memcpy(final,i->p,SIZE);assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){memcpy(i->p,original,SIZE);memcpy(i->stable,original,SIZE);i->ops=0;i->cut=cut;i->immediate=mode;assert(recover(i)==-5);memcpy(i->p,i->stable,SIZE);i->cut=0;assert(recover(i)>=0);assert(!mount_image(i));same_home(i,final,j,jl);}free(original);free(final);printf("[META] PASS interrupted recovery: %u cuts\n",ops*2);return ops*2;}
int main(int argc,char **argv){assert(argc==3||argc==4);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));unsigned initial=s.fs.free_blocks;for(unsigned k=0;k<MD_LIMIT;k++)payload[k]=(unsigned char)(k%251);
    unsigned cuts=0;if(argc==4)goto replay_only;cuts+=crash_op(&i,MD_MKDIR,"/disk/work",0,0);assert(!operation(MD_MKDIR,"/disk/work/sub",0,0));assert(operation(MD_RMDIR,"/disk/work",0,0)==-39);
    cuts+=crash_op(&i,MD_CREATE,"/disk/work/sub/data",0,BASELINE_LIMIT);verify("/disk/work/sub/data",BASELINE_LIMIT);
    cuts+=crash_op(&i,MD_COPY,"/disk/work/sub/data","/disk/work/copy",BASELINE_LIMIT);verify("/disk/work/copy",BASELINE_LIMIT);
    cuts+=crash_op(&i,MD_RENAME,"/disk/work/copy","/disk/moved",0);assert(vf_lookup(&v,"/disk/work/copy")==-2);verify("/disk/moved",BASELINE_LIMIT);
    cuts+=crash_op(&i,MD_REPLACE,"/disk/moved",0,5000);verify("/disk/moved",5000);
    save(argv[2],"meta-populated.ext4",i.p);
    cuts+=crash_op(&i,MD_UNLINK,"/disk/moved",0,0);assert(!operation(MD_UNLINK,"/disk/work/sub/data",0,0));
    cuts+=crash_op(&i,MD_RMDIR,"/disk/work/sub",0,0);assert(!operation(MD_RMDIR,"/disk/work",0,0));assert(s.fs.free_blocks==initial);
    /* Retain the previous dense 64 KiB regression as well as the new limit. */
    cuts+=crash_op(&i,MD_CREATE,"/disk/large64",0,64u*1024u);verify("/disk/large64",64u*1024u);
    assert(!operation(MD_UNLINK,"/disk/large64",0,0));
    cuts+=crash_op(&i,MD_CREATE,"/disk/large",0,MD_LIMIT);verify("/disk/large",MD_LIMIT);
    assert(!operation(MD_COPY,"/disk/large","/disk/large-copy",MD_LIMIT));verify("/disk/large-copy",MD_LIMIT);
    save(argv[2],"meta-large.ext4",i.p);
    /* 32 separated nonzero logical blocks force an external extent leaf.
     * Exercise both inline -> leaf and leaf -> inline transitions and ensure
     * the leaf's own sector count and ownership survive remount/replay. */
    memset(payload,0,MD_LIMIT);
    for(unsigned k=0;k<MD_LIMIT/TX_BS;k+=2)payload[k*TX_BS+17]=(unsigned char)(k+1);
    cuts+=crash_op(&i,MD_REPLACE,"/disk/large",0,MD_LIMIT);verify("/disk/large",MD_LIMIT);
    struct ex_inode fragmented;
    int idx=vf_lookup(&v,"/disk/large");unsigned ino=s.inode[idx];
    assert(!ex_inode_get(&s.fs,ino,&fragmented));
    assert(le16(fragmented.extent+6)==1&&le16(fragmented.extent+2)==1&&fragmented.sectors==33*8);
    unsigned leaf=le32(fragmented.extent+16);assert(leaf&&le16(i.p+leaf*TX_BS+2)==32);
    save(argv[2],"meta-fragmented.ext4",i.p);
    /* Corrupt a leaf in three ways; mount/audit must refuse before any write. */
    unsigned char *l=i.p+leaf*TX_BS;
    uint32_t first=le32(l+20),second=le32(l+32);
    tx_le32(l+32,first);i.ops=0;assert(mount_image(&i)<0&&!i.ops);tx_le32(l+32,second);
    unsigned orig=le16(l+2);tx_le16(l+2,341);assert(mount_image(&i)<0&&!i.ops);tx_le16(l+2,orig);
    assert(!mount_image(&i));unsigned persist_block=(unsigned)(p.lba/8);
    tx_le32(l+20,persist_block);assert(mount_image(&i)<0&&!i.ops);tx_le32(l+20,first);
    assert(!mount_image(&i));
    printf("[META] PASS 32 extent leaf, sector accounting, alias and malformed leaf refusal\n");
    memset(payload,0,MD_LIMIT);
    cuts+=crash_op(&i,MD_REPLACE,"/disk/large",0,MD_LIMIT);verify("/disk/large",MD_LIMIT);
    struct ex_inode sparse;
    assert(!ex_inode_get(&s.fs,s.inode[vf_lookup(&v,"/disk/large")],&sparse));
    assert(sparse.size==MD_LIMIT&&!sparse.sectors&&!le16(sparse.extent+2));
    for(unsigned k=0;k<MD_LIMIT;k++)payload[k]=(unsigned char)(k%251);
    assert(!operation(MD_REPLACE,"/disk/large",0,3*TX_BS));verify("/disk/large",3*TX_BS);
    assert(!operation(MD_UNLINK,"/disk/large",0,0)&&!operation(MD_UNLINK,"/disk/large-copy",0,0));
    for(unsigned k=0;k<96;k++){assert(!operation(MD_CREATE,"/disk/reuse",0,32));assert(!operation(MD_UNLINK,"/disk/reuse",0,0));}assert(t.wraps&&s.fs.free_blocks==initial);assert(!mount_image(&i));assert(vf_lookup(&v,"/disk/reuse")==-2);save(argv[2],"meta-clean.ext4",i.p);
replay_only:;
    char path[512];snprintf(path,sizeof(path),"%s/tx-crash-committed.ext4",argv[2]);cuts+=recover_crash(&i,path);
    /* Bad descriptor: reject before modifying any sector. */
    f=fopen(path,"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));unsigned j=t.journal;unsigned start=tx_be32(i.p+j*4096+28);assert(start);tx_putbe(i.p+(j+start)*4096+12,j);i.ops=i.cut=0;assert(recover(&i)<0&&i.ops==0);
    if(argc==3)printf("[META] PASS %u crash cuts, nested directories, 16/64/256 KiB files, external extent leaf, sparse conversion, copy/rename/resize/remove, 96 reuse cycles and journal wrap, malformed journal refusal\n",cuts);else printf("[META] PASS %u recovery cuts, malformed journal refusal\n",cuts);free(i.p);free(i.stable);return 0;}
