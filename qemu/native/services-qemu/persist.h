#ifndef VM_PERSIST_H
#define VM_PERSIST_H
#include "storage.h"
#include "extent-tree.h"
#include "group-layout.h"
/* Deliberately narrow RW profile: a single preallocated regular file, exactly
 * 64 bytes, in a clean bounded 4KiB EXT4 image; the target has one inline extent.
 * No metadata updates, no allocation, no journal writes. Trust only a private
 * disposable image created by mkdisk; this is not a full filesystem checker. */
#define PERSIST_PATH "/disk/persist.txt"
#define PERSIST_SIZE 64u
struct persist {int node;uint64_t lba;unsigned enabled,failed,writes,flushes;};
struct persist_extent_context {uint64_t target;unsigned self;};
static inline int persist_visit_extent(void *ctx,uint32_t block,unsigned len){
    struct persist_extent_context *c=ctx;
    return !c->self&&c->target>=block&&c->target-block<len?-22:0;
}
static inline int persist_enable(struct persist *p,struct storage *s,const struct vf_fs *v){
    *p=(struct persist){.node=-1};struct ex_fs *f=&s->fs;
    if(!s->mounted||!s->cache.dev.write_sector||!s->cache.dev.flush)return -30;
    if(!rw_geometry(f))return -95;
    int idx=vf_lookup(v,PERSIST_PATH);if(idx<0)return idx;
    if(v->node[idx].type!=VF_REG||v->node[idx].size!=PERSIST_SIZE)return -95;
    uint32_t target=s->inode[idx];if(target<11)return -22;
    for(unsigned i=0;i<v->count;i++)if(i!=(unsigned)idx&&s->inode[i]==target)return -22;
    unsigned char sb[1024],raw[128],ib[512],bb[4096];
    if(ex_read(f,1024,sb,sizeof(sb)))return -5;
    if(!rw_profile(f,sb,0))return -95;
    unsigned sparse=le32(sb+100)&1;
    struct ex_inode x;uint64_t phys;
    if(ex_inode_get(f,target,&x)||le16(x.extent+6)||le16(x.extent+2)!=1||le32(x.extent+12)||le16(x.extent+16)!=1||ex_map(f,&x,0,&phys)||!phys)return -22;
    for(unsigned g=0;g<f->groups;g++){
        struct rw_group a;int rc=rw_group_read(f,sparse,g,&a);if(rc)return rc;
        if(rw_metadata(&a,(uint32_t)phys))return -22;
        if(phys>=a.start&&phys<a.end){unsigned bit=(unsigned)phys-a.start;unsigned char byte;if(ex_read(f,(uint64_t)a.bmap*4096+bit/8,&byte,1)||!(byte&(1u<<(bit%8))))return -22;}
        for(unsigned i=0;i<f->ipg;i++){
            unsigned local=i%4096;if(!local){unsigned n=(f->ipg-i+7)/8;if(n>sizeof(ib))n=sizeof(ib);if(ex_read(f,(uint64_t)a.imap*4096+i/8,ib,n))return -5;}
            unsigned ino=g*f->ipg+i+1;
            if(!(ib[local/8]&(1u<<(local%8))))continue;
            if(ex_read(f,(uint64_t)a.table*4096+(uint64_t)i*f->isize,raw,sizeof(raw)))return -5;
            if(le32(raw+104)||!ex_valid_size(f,raw))return -95;
            if((le16(raw)&0xf000)==0xa000){if(ino==target||!le16(raw+26)||le32(raw+20)||!ex_fast_link(raw))return -95;continue;}
            if(!le32(raw+28)){if(ino==target)return -95;if(le16(raw+26)&&((le16(raw)&0xf000)!=0x8000||le32(raw+32)!=0x80000||le16(raw+40)!=0xf30a||le16(raw+42)||le16(raw+44)!=4||le16(raw+46)))return -95;continue;}
            if(le32(raw+32)!=0x80000||le16(raw+40)!=0xf30a||le16(raw+46)>EX_TREE_DEPTH||le16(raw+44)!=4||!le16(raw+42)||le16(raw+42)>4)return -95;
            if(ino==target&&((le16(raw)&0xf000)!=0x8000||le16(raw+26)!=1||le32(raw+28)!=8))return -22;
            struct persist_extent_context context={phys,ino==target};unsigned allocated;
            rc=ex_walk_written(f,raw+40,ex_raw_size(raw),bb,persist_visit_extent,&context,&allocated);
            if(rc)return rc;if((uint64_t)allocated*8!=le32(raw+28))return -22;
        }
    }
    struct ex_inode journal;uint64_t jphys;unsigned char js[64];
    if(ex_inode_get(f,8,&journal)||ex_map(f,&journal,0,&jphys)||!jphys||ex_read(f,jphys*4096,js,sizeof(js)))return -95;
    if(js[0]!=0xc0||js[1]!=0x3b||js[2]!=0x39||js[3]!=0x98||le32(js+28)||le32(js+32))return -95;
    p->node=idx;p->lba=f->part.start+phys*8;p->enabled=1;return 0;
}
static inline int persist_sync(struct persist *p,struct storage *s){
    if(p->failed)return -5;if(!p->enabled)return 0;
    if(bc_flush(&s->cache)){p->enabled=0;p->failed=1;return -5;}p->flushes++;return 0;
}
static inline int persist_write(struct persist *p,struct storage *s,unsigned idx,unsigned off,const unsigned char *data,unsigned n){
    if(p->failed)return -5;if(!p->enabled||idx!=(unsigned)p->node)return -30;
    if(off>PERSIST_SIZE||n>PERSIST_SIZE-off)return -28;if(!n)return 0;
    unsigned char sector[512];if(bc_read(&s->cache,p->lba*512,sector,512))goto bad;
    for(unsigned j=0;j<n;j++)sector[off+j]=data[j];
    if(bc_stage_sector(&s->cache,p->lba,sector))goto bad;
    if(persist_sync(p,s))return -5;p->writes++;return 0;
bad:p->enabled=0;p->failed=1;return -5;
}
#endif
