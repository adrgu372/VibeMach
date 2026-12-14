#ifndef VM_EXT4RO_H
#define VM_EXT4RO_H
#include "block.h"
#include "abi/file_calls.h"
#include "abi/storage_limits.h"
struct ex_fs {struct blockcache *cache;struct partition part;uint32_t blocks,free_blocks,inodes,bpg,ipg,first,bs,isize,groups,ro,gdt_blocks;};
struct ex_inode {
    uint64_t size;
    uint32_t flags,uid,gid,sectors;
    uint16_t mode,links;
    struct vm_file_time atime,mtime,ctime;
    unsigned char extent[60];
};

static inline uint64_t ex_size_limit(const struct ex_fs *f){return (uint64_t)UINT32_MAX*f->bs;}
static inline uint64_t ex_raw_size(const unsigned char *r){return le32(r+4)|((uint64_t)le32(r+108)<<32);}
static inline int ex_valid_size(const struct ex_fs *f,const unsigned char *r){
    uint64_t n=ex_raw_size(r);
    return n<=ex_size_limit(f)&&(!le32(r+108)||(le16(r)&0xf000)==0x8000)&&(n<=INT32_MAX||(f->ro&2));
}
static inline struct vm_file_time ex_timestamp(uint32_t low, uint32_t extra) {
    return (struct vm_file_time){
        .seconds = (int64_t)(int32_t)low + ((int64_t)(extra & 3) << 32),
        .nanoseconds = extra >> 2,
    };
}
static inline int ex_read(struct ex_fs *f,uint64_t off,void *dst,size_t n){if(off>f->part.count*512||n>f->part.count*512-off)return -5;return bc_read(f->cache,f->part.start*512+off,dst,n);}
/* Narrow format profile: clean fs, 32-bit groups, extents, no metadata
 * checksums, htree, encryption, inline data, bigalloc, or journal replay. */
static inline int ex_mount_mode(struct ex_fs *f,struct blockcache *c,struct partition p,unsigned recovery){
    unsigned char s[1024];if(p.start>=c->dev.sectors||p.count>c->dev.sectors-p.start||p.count<4||c->dev.sectors>UINT64_MAX/512)return -22;
    *f=(struct ex_fs){.cache=c,.part=p};if(ex_read(f,1024,s,sizeof(s)))return -5;
    if(le16(s+56)!=0xef53||le32(s+76)!=1||le16(s+58)!=1)return -22;
    uint32_t log=le32(s+24),compat=le32(s+92),inc=le32(s+96),ro=le32(s+100);
    if(log>2||le32(s+28)!=log||(compat&~0x3cu)||(inc&~(recovery?0x46u:0x42u))||(inc&0x42u)!=0x42u||(ro&~3u))return -95;
    f->ro=ro;f->bs=1024u<<log;f->blocks=le32(s+4);f->free_blocks=le32(s+12);f->inodes=le32(s);f->first=le32(s+20);f->bpg=le32(s+32);f->ipg=le32(s+40);f->isize=le16(s+88);
    if(f->first!=(log?0u:1u)||f->blocks<=f->first||f->free_blocks>f->blocks||!f->inodes||!f->bpg||!f->ipg||f->bpg>f->bs*8||f->ipg>f->bs*8||f->isize<128||f->isize>f->bs||f->bs%f->isize||((uint64_t)f->blocks*f->bs>p.count*512))return -22;
    f->groups=(uint32_t)(((uint64_t)f->blocks-f->first+f->bpg-1)/f->bpg);if((uint64_t)f->groups*f->ipg<f->inodes)return -22;f->gdt_blocks=(uint32_t)(((uint64_t)f->groups*32+f->bs-1)/f->bs);if(f->gdt_blocks>=f->blocks-f->first)return -22;for(unsigned g=0;g<f->groups;g++){unsigned char gd[32];if(ex_read(f,(uint64_t)(f->first+1)*f->bs+(uint64_t)g*32,gd,32))return -5;if((le16(gd+18)&~4u)||le16(gd+28))return -22;}return 0;
}
static inline int ex_mount(struct ex_fs *f,struct blockcache *c,struct partition p){return ex_mount_mode(f,c,p,0);}
static inline int ex_fast_link(const unsigned char *r){
    unsigned n=le32(r+4);if((le16(r)&0xf000)!=0xa000||!n||n>59||le32(r+108)||le32(r+28)||le32(r+32)||le32(r+104)||le16(r+116)||le16(r+118))return 0;
    for(unsigned j=0;j<n;j++)if(!r[40+j])return 0;return 1;
}
static inline int ex_inode_get(struct ex_fs *f,uint32_t ino,struct ex_inode *v){
    if(!ino||ino>f->inodes)return -22;unsigned char gd[32],raw[160];uint32_t group=(ino-1)/f->ipg,idx=(ino-1)%f->ipg;
    if(group>=f->groups||ex_read(f,(uint64_t)(f->first+1)*f->bs+(uint64_t)group*32,gd,32))return -5;
    uint32_t bitmap=le32(gd+4),table=le32(gd+8);unsigned char bit;
    if(!bitmap||bitmap>=f->blocks||ex_read(f,(uint64_t)bitmap*f->bs+idx/8,&bit,1)||!(bit&(1u<<(idx%8))))return -22;
    uint64_t off=(uint64_t)table*f->bs+(uint64_t)idx*f->isize;
    unsigned bytes = f->isize >= sizeof(raw) ? sizeof(raw) : 128;
    if(!table||table>=f->blocks||off+bytes>(uint64_t)f->blocks*f->bs||ex_read(f,off,raw,bytes))return -5;
    unsigned extra = bytes >= 160 ? le16(raw + 128) : 0;
    if (extra > f->isize - 128 || (extra & 3)) return -22;
    v->mode=le16(raw);v->size=ex_raw_size(raw);v->flags=le32(raw+32);
    v->links=le16(raw+26);v->sectors=le32(raw+28);
    v->uid=le16(raw+2)|(uint32_t)le16(raw+120)<<16;
    v->gid=le16(raw+24)|(uint32_t)le16(raw+122)<<16;
    v->atime=ex_timestamp(le32(raw+8),extra>=16?le32(raw+140):0);
    v->mtime=ex_timestamp(le32(raw+16),extra>=12?le32(raw+136):0);
    v->ctime=ex_timestamp(le32(raw+12),extra>=8?le32(raw+132):0);
    if(v->atime.nanoseconds>=1000000000||v->mtime.nanoseconds>=1000000000||v->ctime.nanoseconds>=1000000000)return -22;
    if(!v->links||le32(raw+20)||!ex_valid_size(f,raw))return -95;
    if((v->mode&0xf000)==0xa000){if(!ex_fast_link(raw))return -95;}
    else if(v->flags!=0x80000u)return -95;
    for(unsigned i=0;i<60;i++)v->extent[i]=raw[40+i];return 0;
}
/* Lookup one logical block. 0 physical = hole/unwritten extent. */
static inline int ex_map(struct ex_fs *f,const struct ex_inode *v,uint32_t logical,uint64_t *physical){
    unsigned char buf[4096];const unsigned char *p=v->extent;unsigned cap=60,expected=le16(p+6);*physical=0;if(expected>5)return -95;
    for(;;){unsigned entries=le16(p+2),max=le16(p+4),depth=le16(p+6);if(le16(p)!=0xf30a||depth!=expected||!max||max>(cap-12)/12||entries>max)return -22;
        uint32_t prev=0;uint64_t end=0,chosen=0;for(unsigned i=0;i<entries;i++){const unsigned char *e=p+12+i*12;uint32_t start=le32(e);if(i&&start<=prev)return -22;prev=start;
            if(depth){uint64_t child=le32(e+4)|((uint64_t)le16(e+8)<<32);if(!child||child>=f->blocks)return -22;if(start<=logical)chosen=child;}
            else {unsigned len=le16(e+4),unwritten=len>32768;if(unwritten)len-=32768;uint64_t block=le32(e+8)|((uint64_t)le16(e+6)<<32);if(!len||start<end||!block||block>=f->blocks||len>f->blocks-block)return -22;end=(uint64_t)start+len;if(end>UINT32_MAX)return -22;if(logical>=start&&logical<end&&!unwritten)*physical=block+logical-start;}
        }
        if(!depth||!chosen)return 0;if(ex_read(f,chosen*f->bs,buf,f->bs))return -5;p=buf;cap=f->bs;expected--;
    }
}
static inline int ex_file_read(struct ex_fs *f,const struct ex_inode *v,uint64_t off,void *dst,unsigned n){
    if(off>v->size||n>v->size-off)return -22;unsigned char *p=dst;while(n){unsigned start=off%f->bs,k=f->bs-start;if(k>n)k=n;uint64_t block;int r=ex_map(f,v,(uint32_t)(off/f->bs),&block);if(r)return r;if(block){r=ex_read(f,block*f->bs+start,p,k);if(r)return r;}else for(unsigned i=0;i<k;i++)p[i]=0;off+=k;p+=k;n-=k;}return 0;
}
/* Directory records, bounded within each filesystem block. */
static inline int ex_next(struct ex_fs *f,const struct ex_inode *v,uint32_t *off,uint32_t *ino,char name[256]){
    if((v->mode&0xf000)!=0x4000||v->size%f->bs)return -20;if(v->size>65536)return -95;
    while(*off<v->size){unsigned char h[8];if(v->size-*off<8||ex_file_read(f,v,*off,h,8))return -5;unsigned rec=le16(h+4),len=h[6];uint32_t i=le32(h);
        if(rec<8||rec%4||rec>f->bs-*off%f->bs||rec>v->size-*off||len>rec-8||i>f->inodes)return -22;
        uint32_t pos=*off;*off+=rec;if(!i)continue;if(!len||ex_file_read(f,v,pos+8,name,len))return -5;for(unsigned j=0;j<len;j++)if(!name[j]||name[j]=='/')return -22;name[len]=0;*ino=i;return 1;
    }return 0;
}
#endif
