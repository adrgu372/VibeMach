#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "range-write.h"
struct image {int fd;uint64_t sectors;unsigned writes,fail_gdt;};
static struct storage s;static struct vf_fs v;static struct persist p;static struct transaction t;
static int rd(void *ctx,uint64_t lba,unsigned char *p){struct image *i=ctx;return lba<i->sectors&&pread(i->fd,p,512,(off_t)lba*512)==512?0:-5;}
static int wr(void *ctx,uint64_t lba,const unsigned char *p){struct image *i=ctx;i->writes++;if(i->fail_gdt&&lba==16)return -5;return lba<i->sectors&&pwrite(i->fd,p,512,(off_t)lba*512)==512?0:-5;}
static int fl(void *ctx){return fsync(((struct image *)ctx)->fd)?-5:0;}
static void connect(struct image *i){memset(&s,0,sizeof(s));memset(&t,0,sizeof(t));memset(&v,0,sizeof(v));s.cache.dev=(struct blockdev){.sectors=i->sectors,.read_sector=rd,.write_sector=wr,.flush=fl,.ctx=i};}
static unsigned mount(struct image *i){connect(i);assert(vf_add(&v,"/",VF_DIR,0,0)>=0);int rc=storage_mount(&s,&v);if(rc)fprintf(stderr,"wide storage mount %d\n",rc);assert(!rc);rc=persist_enable(&p,&s,&v);if(rc)fprintf(stderr,"wide persist %d\n",rc);assert(!rc);rc=tx_enable(&t,&s,&p);if(rc)fprintf(stderr,"wide audit %d\n",rc);assert(!rc);int n=vf_lookup(&v,"/disk/wide");assert(n>=0);assert(s.fs.groups==129&&s.fs.gdt_blocks==2&&s.inode[n]>128*s.fs.ipg);return (unsigned)n;}
static void check(struct image *i,unsigned n,const char *text,unsigned len){struct ex_inode x;uint64_t b;unsigned char out[64];assert(!ex_inode_get(&s.fs,s.inode[n],&x)&&x.size==len&&!ex_map(&s.fs,&x,0,&b)&&b/s.fs.bpg==128);assert(!storage_read(&s,n,0,out,len)&&!memcmp(out,text,len));(void)i;}
int main(int argc,char **argv){assert(argc==2);struct image i={.fd=open(argv[1],O_RDWR)};assert(i.fd>=0);struct stat st;assert(!fstat(i.fd,&st));i.sectors=(uint64_t)st.st_size/512;
    unsigned n=mount(&i),initial=s.fs.free_blocks;unsigned char gd[32],backup[3*4096],got[sizeof(backup)];struct rw_group a;
    assert(!tx_descriptor(&s,128,gd,&a));unsigned free=le16(gd+12);assert(pread(i.fd,backup,sizeof(backup),(off_t)s.fs.bpg*4096)==sizeof(backup));
    const char text[]="second GDT block";i.fail_gdt=1;int rc=md_write_range(&t,&s,&v,&p,n,0,(const unsigned char*)text,sizeof(text)-1);assert(rc==-5&&t.failed&&p.failed);
    /* The commit record is durable, but checkpoint of GDT block 2 stopped. */
    connect(&i);assert(tx_recover(&t,&s)==-5);i.fail_gdt=0;connect(&i);assert(tx_recover(&t,&s)==2);n=mount(&i);check(&i,n,text,sizeof(text)-1);assert(s.fs.free_blocks==initial-1);
    assert(!tx_descriptor(&s,128,gd,&a)&&le16(gd+12)==free-1);assert(pread(i.fd,got,sizeof(got),(off_t)s.fs.bpg*4096)==sizeof(got)&&!memcmp(backup,got,sizeof(got)));
    /* Truncate updates group 128's bitmap and the second GDT block. */
    assert(!md_resize(&t,&s,&v,&p,n,0));n=mount(&i);assert(v.node[n].size==0&&s.fs.free_blocks==initial);assert(!tx_descriptor(&s,128,gd,&a)&&le16(gd+12)==free);
    assert(!md_write_range(&t,&s,&v,&p,n,0,(const unsigned char*)text,sizeof(text)-1));n=mount(&i);check(&i,n,text,sizeof(text)-1);
    assert(!close(i.fd));printf("[WIDE] PASS %u groups, two GDT blocks, %llu bytes, group 128 allocation, interrupted checkpoint/replay, truncate and backup preservation\n",s.fs.groups,(unsigned long long)i.sectors*512);return 0;
}
