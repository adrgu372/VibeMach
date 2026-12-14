/* Exercise the exact guest allocator and JBD2 recovery with two block groups. */
#define main legacy_tx_main
#include "tx-test.c"
#undef main
#include "metadata.h"
static unsigned char payload[MD_LIMIT],got[MD_LIMIT];
static unsigned op(unsigned kind,const char *a,const char *b,unsigned n){int r=md_operation(&t,&s,&v,&p,kind,a,b,payload,n);if(r)fprintf(stderr,"multi op %u %s: %d\n",kind,a,r);return (unsigned)r;}
static void connect(struct image *i){memset(&s,0,sizeof(s));memset(&t,0,sizeof(t));s.cache.dev=(struct blockdev){.sectors=SIZE/512,.read_sector=rd,.ctx=i,.write_sector=wr,.flush=fl};}
static void compare_home(struct image *i,const unsigned char *expect,unsigned j,unsigned jl){assert(!memcmp(i->p,expect,j*4096));assert(!memcmp(i->p+(j+jl)*4096,expect+(j+jl)*4096,SIZE-(j+jl)*4096));}
static unsigned crashes(struct image *i,unsigned kind,const char *a,const char *b,unsigned len,const char *dir){
    unsigned char *old=malloc(SIZE),*next=malloc(SIZE);assert(old&&next);memcpy(old,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    assert(!op(kind,a,b,len));unsigned ops=i->ops;memcpy(next,i->p,SIZE);unsigned before=0,after=0,fixture=0;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,old,SIZE);memcpy(i->stable,old,SIZE);i->ops=0;i->cut=cut;i->immediate=mode;assert(!mount_image(i));assert(md_operation(&t,&s,&v,&p,kind,a,b,payload,len)==-5);assert(t.failed&&p.failed);
        memcpy(i->p,i->stable,SIZE);i->cut=0;
        if(dir&&!fixture&&(i->p[1120]&4)&&tx_be32(i->p+j*4096+28)&&memcmp(i->p+4096,old+4096,4096)){save(dir,"multi-crash-checkpoint.ext4",i->p);fixture=1;}
        connect(i);int rc=tx_recover(&t,&s);if(rc<0)fprintf(stderr,"multi replay kind=%u mode=%u cut=%u rc=%d\n",kind,mode,cut,rc);assert(rc>=0);assert(!mount_image(i));
        if(!memcmp(i->p,old,j*4096)&&!memcmp(i->p+(j+jl)*4096,old+(j+jl)*4096,SIZE-(j+jl)*4096)){compare_home(i,old,j,jl);before++;}else{compare_home(i,next,j,jl);after++;}
        connect(i);assert(!tx_recover(&t,&s));
    }
    assert(before&&after&&(!dir||fixture));memcpy(i->p,next,SIZE);memcpy(i->stable,next,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));free(old);free(next);printf("[MULTI] PASS op %u %s: %u crash cuts (%u old, %u new)\n",kind,a,ops*2,before,after);fflush(stdout);return ops*2;
}
static unsigned replay_cuts(struct image *i,const char *dir){
    char path[512];assert(snprintf(path,sizeof(path),"%s/multi-crash-checkpoint.ext4",dir)>0);
    FILE *f=fopen(path,"rb");assert(f&&fread(i->p,1,SIZE,f)==SIZE&&!fclose(f));
    unsigned char *old=malloc(SIZE),*final=malloc(SIZE);assert(old&&final);memcpy(old,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=i->ops=i->immediate=0;connect(i);assert(tx_recover(&t,&s)==2);unsigned ops=i->ops;memcpy(final,i->p,SIZE);assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,old,SIZE);memcpy(i->stable,old,SIZE);i->ops=0;i->cut=cut;i->immediate=mode;connect(i);assert(tx_recover(&t,&s)==-5);
        memcpy(i->p,i->stable,SIZE);i->cut=0;connect(i);assert(tx_recover(&t,&s)>=0);assert(!mount_image(i));compare_home(i,final,j,jl);
    }
    /* A forged destination pointing at a backup superblock is never replayed. */
    memcpy(i->p,old,SIZE);unsigned start=tx_be32(i->p+j*4096+28);unsigned char *desc=i->p+(j+start)*4096;unsigned at=12,last=0,tags=0,flags;do{last=at;flags=tx_be32(desc+at+4);at+=8+(flags&2?0:16);tags++;assert(tags<=TX_MAX);}while(!(flags&8));assert(tags>4);tx_putbe(desc+last,s.fs.bpg);i->ops=i->cut=0;connect(i);assert(tx_recover(&t,&s)<0&&!i->ops);
    free(old);free(final);printf("[MULTI] PASS interrupted replay and backup destination refusal: %u cuts\n",ops*2);return ops*2;
}
static unsigned inode(const char *path){int idx=vf_lookup(&v,path);assert(idx>=0);return s.inode[idx];}
int main(int argc,char **argv){
    assert(argc==3);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};unsigned char *original=malloc(SIZE);assert(i.p&&i.stable&&original);FILE *f=fopen(argv[1],"rb");assert(f&&fread(original,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.p,original,SIZE);memcpy(i.stable,original,SIZE);
    int rc=mount_image(&i);if(rc)fprintf(stderr,"multi mount rc=%d\n",rc);assert(!rc&&s.fs.groups==2);unsigned initial_free=s.fs.free_blocks,ipg=s.fs.ipg,bpg=s.fs.bpg;
    for(unsigned k=0;k<MD_LIMIT;k++)payload[k]=(unsigned char)(k%251);
    unsigned cuts=crashes(&i,MD_MKDIR,"/disk/group",0,0,0);assert(inode("/disk/group")>ipg);
    char names[48][64];unsigned count=0;
    /* Fill group 1 through actual journaled file creation, leaving one block. */
    while(le16(i.p+4096+32+12)>1){unsigned n=le16(i.p+4096+32+12)-1;if(n>MD_LIMIT/4096)n=MD_LIMIT/4096;assert(count<48);snprintf(names[count],sizeof(names[count]),"/disk/group/f%u",count);assert(!op(MD_CREATE,names[count],0,n*4096));assert(inode(names[count])>ipg);count++;}
    assert(le16(i.p+4096+32+12)==1);
    cuts+=crashes(&i,MD_CREATE,"/disk/group/cross",0,8192,argv[2]);unsigned ino=inode("/disk/group/cross");assert(ino>ipg);struct ex_inode x;uint64_t a,b;assert(!ex_inode_get(&s.fs,ino,&x)&&!ex_map(&s.fs,&x,0,&a)&&!ex_map(&s.fs,&x,1,&b)&&a>=bpg&&b<bpg);int idx=vf_lookup(&v,"/disk/group/cross");assert(!storage_read(&s,idx,0,got,8192)&&!memcmp(got,payload,8192));
    assert(!op(MD_RENAME,"/disk/group/cross","/disk/cross",0)&&inode("/disk/cross")==ino);assert(!mount_image(&i));save(argv[2],"multi-cross.ext4",i.p);
    cuts+=crashes(&i,MD_UNLINK,"/disk/cross",0,0,0);
    for(unsigned k=0;k<count;k++)assert(!op(MD_UNLINK,names[k],0,0));
    assert(!op(MD_RMDIR,"/disk/group",0,0));assert(!mount_image(&i)&&s.fs.free_blocks==initial_free);assert(le32(i.p+1040)==le32(original+1040));
    assert(!memcmp(i.p+(uint64_t)bpg*4096,original+(uint64_t)bpg*4096,8192));save(argv[2],"multi-clean.ext4",i.p);
    /* Reject overlapping metadata, incorrect secondary counters, and missing
     * allocated backup block. Neither audit nor mount may issue writes. */
    unsigned char *d=i.p+4096+32;uint32_t bitmap=le32(d);tx_le32(d+4,bitmap);i.ops=0;assert(mount_image(&i)<0&&!i.ops);memcpy(i.p,original,SIZE);
    d=i.p+4096+32;tx_le16(d+12,le16(d+12)+1);i.ops=0;assert(mount_image(&i)<0&&!i.ops);memcpy(i.p,original,SIZE);
    md_clear(i.p+(uint64_t)bitmap*4096,0);i.ops=0;assert(mount_image(&i)<0&&!i.ops);
    cuts+=replay_cuts(&i,argv[2]);
    printf("[MULTI] PASS two groups, %u fill files, cross-group extent, rename, release, backup preservation, corruption refusal; %u crash cuts\n",count,cuts);free(i.p);free(i.stable);free(original);return 0;
}
