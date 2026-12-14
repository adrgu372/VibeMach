#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include "persist.h"
struct image {unsigned char *p;size_t n;unsigned writes,flushes,fail_write,fail_flush;};
static int rd(void *ctx,uint64_t lba,unsigned char *p){struct image *i=ctx;if(lba>=i->n/512)return -5;memcpy(p,i->p+lba*512,512);return 0;}
static int wr(void *ctx,uint64_t lba,const unsigned char *p){struct image *i=ctx;i->writes++;if(lba>=i->n/512||i->fail_write)return -5;memcpy(i->p+lba*512,p,512);return 0;}
static int fl(void *ctx){struct image *i=ctx;i->flushes++;return i->fail_flush?-5:0;}
static struct storage s;
static struct vf_fs v;
static struct persist p;
static int mount_image(struct image *i,int rw){memset(&s,0,sizeof(s));memset(&v,0,sizeof(v));s.cache.dev=(struct blockdev){.sectors=i->n/512,.read_sector=rd,.ctx=i,.write_sector=rw?wr:0,.flush=rw?fl:0};assert(vf_add(&v,"/",VF_DIR,0,0)>=0);assert(!storage_mount(&s,&v));return persist_enable(&p,&s,&v);}
int main(int argc,char **argv){assert(argc==3);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);size_t n=ftell(f);rewind(f);struct image i={.p=malloc(n),.n=n};unsigned char *before=malloc(n);assert(i.p&&before&&fread(i.p,1,n,f)==n);fclose(f);memcpy(before,i.p,n);
 assert(mount_image(&i,0)==-30);assert(!p.enabled);int rc=mount_image(&i,1);if(rc)fprintf(stderr,"persist_enable rc=%d\n",rc);assert(!rc&&p.enabled);
 int idx=p.node;uint64_t off=p.lba*512;unsigned char orig[64],out[64];assert(!storage_read(&s,idx,0,orig,64));assert(!memcmp(orig,"VibeMach",8));
 struct vf_table t={0};assert(vf_open_mode(&v,&t,PERSIST_PATH,3,idx)==0);assert(vf_open_mode(&v,&t,"/disk/hello.txt",2,idx)==-30);assert(vf_open_mode(&v,&t,"/disk",2,idx)==-30);assert(vf_open_mode(&v,&t,"/disk/bin/hello",2,idx)==-30);
 assert(persist_write(&p,&s,idx,63,(const unsigned char*)"xx",2)==-28);assert(persist_write(&p,&s,idx,0,orig,65)==-28);assert(persist_write(&p,&s,0,0,orig,1)==-30);assert(!i.writes&&!i.flushes);
 assert(!persist_write(&p,&s,idx,0,(const unsigned char*)"PERSISTED",9));assert(i.writes==1&&i.flushes==1);assert(!storage_read(&s,idx,0,out,64));assert(!memcmp(out,"PERSISTED",9)&&!memcmp(out+9,orig+9,55));
 assert(!memcmp(before,i.p,off)&&!memcmp(before+off+9,i.p+off+9,n-off-9));assert(!mount_image(&i,1));assert(!storage_read(&s,p.node,0,out,64)&&!memcmp(out,"PERSISTED",9));
 f=fopen(argv[2],"wb");assert(f&&fwrite(i.p,1,n,f)==n&&!fflush(f)&&!fsync(fileno(f))&&!fclose(f));
 /* Corrupt target extent to alias another data block or metadata. */
 uint32_t target=s.inode[p.node];unsigned char *gd=i.p+4096;uint32_t table=le32(gd+8);unsigned char *raw=i.p+(uint64_t)table*4096+(uint64_t)(target-1)*s.fs.isize;unsigned char saved[4];memcpy(saved,raw+60,4);struct ex_inode other;uint64_t phys;assert(!ex_inode_get(&s.fs,s.inode[vf_lookup(&v,"/disk/hello.txt")],&other)&&!ex_map(&s.fs,&other,0,&phys));for(unsigned j=0;j<4;j++)raw[60+j]=(unsigned char)(phys>>(8*j));assert(mount_image(&i,1)<0);uint32_t bmap=le32(gd);for(unsigned j=0;j<4;j++)raw[60+j]=(unsigned char)(bmap>>(8*j));assert(mount_image(&i,1)<0);memcpy(raw+60,saved,4);
 assert(!mount_image(&i,1));i.fail_write=1;assert(persist_write(&p,&s,p.node,0,orig,1)==-5&&p.failed&&!p.enabled);unsigned w=i.writes;assert(persist_write(&p,&s,p.node,0,orig,1)==-5&&i.writes==w);assert(persist_sync(&p,&s)==-5);i.fail_write=0;
 assert(!mount_image(&i,1));i.fail_flush=1;assert(persist_write(&p,&s,p.node,0,orig,1)==-5&&p.failed&&!p.enabled);w=i.writes;assert(persist_write(&p,&s,p.node,0,orig,1)==-5&&i.writes==w);assert(persist_sync(&p,&s)==-5);
 free(before);free(i.p);puts("[HOST] PASS fixed-file write, flush, cache invalidation, remount persistence, exact image diff, RO, range, metadata/alias refusal, injected write and flush errors");return 0;}
