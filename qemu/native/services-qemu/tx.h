#ifndef VM_TX_H
#define VM_TX_H
#include "persist.h"
#include "abi/storage_limits.h"
/* Bounded multi-group private EXT4 profile; one synchronous JBD2 transaction at a time.
 * No checksum/revoke/64-bit/fast-commit support. Dirty media is refused by
 * ex_mount until the bounded journal recovery has run.
 * The filesystem worker serializes all callers. Workspace stays off CPU stacks. */
#define TX_BS 4096u
#define TX_MAX (VM_EXT4_MUTATION_LIMIT / TX_BS + 32u)
_Static_assert(12u + 16u + TX_MAX * 8u <= TX_BS, "journal descriptor overflow");
#define JMAGIC 0xc03b3998u
struct md_run {uint32_t logical,physical,count;};
struct md_runs {unsigned n;uint32_t leaf;struct md_run run[EX_LEAF_EXTENTS+2];};
struct transaction {
    unsigned enabled,failed,commits,n;uint32_t journal,jlen,first,seq,cursor,wraps,wall_seconds,bmap,imap,table,nt,root;
    uint32_t audit_first,audit_count;
    unsigned char uuid[16],owners[131072],img[TX_MAX][TX_BS],scratch[TX_BS],raw[TX_BS];uint32_t target[TX_MAX];
    struct md_runs runs;unsigned char tree_entries[EX_LEAF_EXTENTS+2][12];
};
static inline void tx_zero(void *p,unsigned n){unsigned char *b=p;while(n--)*b++=0;}
static inline void tx_copy(void *p,const void *q,unsigned n){unsigned char *b=p;const unsigned char *a=q;while(n--)*b++=*a++;}
static inline void tx_le16(unsigned char *p,uint32_t v){p[0]=v;p[1]=v>>8;}
static inline void tx_le32(unsigned char *p,uint32_t v){tx_le16(p,v);tx_le16(p+2,v>>16);}
static inline uint32_t tx_be32(const unsigned char *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static inline void tx_putbe(unsigned char *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static inline int tx_bit(const unsigned char *p,unsigned b){return !!(p[b/8]&(1u<<(b%8)));}
static inline void tx_set(unsigned char *p,unsigned b){p[b/8]|=1u<<(b%8);}
static inline int tx_read(struct storage *s,uint32_t b,void *p){if(b>=s->fs.blocks)return -5;return ex_read(&s->fs,(uint64_t)b*TX_BS,p,TX_BS);}
static inline int tx_write(struct storage *s,uint32_t b,const unsigned char *p){if(b>=s->fs.blocks)return -5;for(unsigned i=0;i<8;i++)if(bc_write_sector(&s->cache,s->fs.part.start+(uint64_t)b*8+i,p+i*512))return -5;return 0;}
static inline int tx_sector(struct storage *s,uint32_t b,unsigned off,const unsigned char *p){return bc_write_sector(&s->cache,s->fs.part.start+(uint64_t)b*8+off,p+off*512);}
static inline int tx_flush(struct storage *s){return bc_flush(&s->cache)?-5:0;}
/* Audit in fixed 4 GiB windows; no volume-sized allocation. The audit
 * runs once on RW mount. All mutations are serialized and exclusively owned. */
static inline int tx_own(struct transaction *t,struct storage *s,uint32_t b,unsigned n){
    if(b>=s->fs.blocks||n>s->fs.blocks-b)return -22;
    uint64_t lo=b,hi=(uint64_t)b+n,first=t->audit_first,end=first+t->audit_count;
    if(lo<first)lo=first;if(hi>end)hi=end;
    for(;lo<hi;lo++){unsigned j=(unsigned)(lo-first);if(tx_bit(t->owners,j))return -22;tx_set(t->owners,j);}return 0;
}
struct tx_owner_context {struct transaction *t;struct storage *s;};
static inline int tx_visit_owned(void *ctx,uint32_t block,unsigned len){
    struct tx_owner_context *c=ctx;return tx_own(c->t,c->s,block,len);
}
static inline int tx_descriptor(struct storage *s,unsigned g,unsigned char gd[32],struct rw_group *a){
    struct ex_fs *f=&s->fs;
    if(g>=f->groups||ex_read(f,4096+(uint64_t)g*32,gd,32))return -5;
    return rw_group_get(f,f->ro&1,g,gd,a);
}
static inline int tx_layout(struct transaction *t,struct storage *s,const unsigned char *sb,unsigned recovery){
    struct ex_fs *f=&s->fs;if(!rw_profile(f,sb,recovery))return -95;
    unsigned char gd[32];struct rw_group a;
    for(unsigned g=0;g<f->groups;g++){
        int rc=tx_descriptor(s,g,gd,&a);if(rc)return rc;
        if(!g){t->bmap=a.bmap;t->imap=a.imap;t->table=a.table;t->nt=a.nt;}
        if((a.backup&&tx_own(t,s,a.start,a.backup))||tx_own(t,s,a.bmap,1)||tx_own(t,s,a.imap,1)||tx_own(t,s,a.table,a.nt))return -22;
    }return 0;
}
static inline int tx_audit(struct transaction *t,struct storage *s){
    struct ex_fs *f=&s->fs;unsigned char *sb=t->img[0],*r=t->raw;
    if(!rw_geometry(f))return -95;
    if(tx_read(s,0,sb))return -5;sb+=1024;
    if(!rw_profile(f,sb,0))return -95;
    t->journal=0;t->root=0;
    uint64_t freei=0,freeb=0;
    unsigned char gd[32];struct rw_group a;
    for(uint64_t base=0;base<f->blocks;base+=t->audit_count){
        t->audit_first=(uint32_t)base;t->audit_count=(unsigned)((uint64_t)f->blocks-base>sizeof(t->owners)*8?sizeof(t->owners)*8:(uint64_t)f->blocks-base);
        tx_zero(t->owners,sizeof(t->owners));
        int rc=tx_layout(t,s,sb,0);if(rc)return rc;
        for(unsigned g=0;g<f->groups;g++){
            if((rc=tx_descriptor(s,g,gd,&a)))return rc;
            unsigned char *ib=t->img[5];if(tx_read(s,a.imap,ib))return -5;
            unsigned usedi=0,dirs=0;
            for(unsigned local=0;local<f->ipg;local++){
                unsigned i=g*f->ipg+local;
                if(!tx_bit(ib,local)){if(i<10)return -22;continue;}usedi++;
                if(ex_read(f,(uint64_t)a.table*TX_BS+(uint64_t)local*f->isize,r,128))return -5;
                unsigned mode=le16(r)&0xf000,links=le16(r+26),sectors=le32(r+28);uint64_t size=ex_raw_size(r);
                if(le32(r+104)||!ex_valid_size(f,r)||le32(r+20))return -95;
                if(!sectors&&!links&&i<10&&i!=1&&i!=7)continue;
                if(mode==0xa000){if(!links||i<10||!ex_fast_link(r))return -95;continue;}
                if(!links||(mode!=0x8000&&mode!=0x4000)||le32(r+32)!=0x80000||le16(r+40)!=0xf30a||le16(r+44)!=4||le16(r+46)>5||le16(r+42)>4)return -95;
                if(mode==0x4000)dirs++;
                if((mode==0x4000||i==7)&&le16(r+46))return -95;
                unsigned count=le16(r+42),total=0;struct tx_owner_context context={t,s};
                int walk=ex_walk_written(f,r+40,size,t->scratch,tx_visit_owned,&context,&total);if(walk)return walk;
                if((uint64_t)total*8!=sectors)return -22;
                if(i==1){if(mode!=0x4000||size!=TX_BS||count!=1||le32(r+52)||le16(r+56)!=1)return -95;t->root=le32(r+60);}
                if(i==7){if(mode!=0x8000||count!=1||le32(r+52)||size%TX_BS||size/TX_BS!=total)return -95;t->journal=le32(r+60);t->jlen=total;}
            }
            if(f->ipg-usedi!=le16(gd+14)||dirs!=le16(gd+16))return -22;
            if(!base)freei+=f->ipg-usedi;
        }
        uint64_t end=base+t->audit_count;
        for(unsigned g=(unsigned)(base/f->bpg);g<f->groups&&(uint64_t)g*f->bpg<end;g++){
            if((rc=tx_descriptor(s,g,gd,&a)))return rc;
            unsigned char *bb=t->img[4];if(tx_read(s,a.bmap,bb))return -5;
            unsigned used=0;for(unsigned b=a.start;b<a.end;b++){
                unsigned bit=tx_bit(bb,b-a.start);used+=bit;
                if(b>=base&&b<end&&bit!=(unsigned)tx_bit(t->owners,(unsigned)(b-base)))return -22;
            }
            if(a.end-a.start-used!=le16(gd+12))return -22;
            if(a.start>=base||!base)freeb+=a.end-a.start-used;
        }
    }
    if(!t->journal||!t->root||freeb!=le32(sb+12)||freei!=le32(sb+16))return -22;
    if(tx_read(s,t->journal,r))return -5;
    if(tx_be32(r)!=JMAGIC||tx_be32(r+4)!=4||tx_be32(r+12)!=TX_BS||tx_be32(r+16)!=t->jlen||tx_be32(r+28)||tx_be32(r+32)||tx_be32(r+36)||tx_be32(r+40)||tx_be32(r+44)||tx_be32(r+64)!=1)return -95;
    t->first=tx_be32(r+20);t->seq=tx_be32(r+24);if(!t->first||t->first>=t->jlen||t->jlen-t->first<7||!t->seq||t->seq==UINT32_MAX)return -95;
    for(unsigned j=0;j<16;j++){if(r[48+j]!=sb[104+j])return -22;t->uuid[j]=r[48+j];}
    /* Preserve legacy fixture transaction slots. */
    if(tx_read(s,1,t->img[1])||tx_read(s,t->bmap,t->img[2])||tx_read(s,t->imap,t->img[3]))return -5;
    return 0;
}
static inline int tx_enable(struct transaction *t,struct storage *s,const struct persist *p){
    t->enabled=0;if(!s->mounted||!p->enabled||!rw_geometry(&s->fs))return -95;
    int r=tx_audit(t,s);if(!r)t->enabled=1;return r;
}
static inline void tx_header(unsigned char *p,unsigned kind,uint32_t seq){tx_putbe(p,JMAGIC);tx_putbe(p+4,kind);tx_putbe(p+8,seq);}
/* Commit protocol: durable log payload, recovery flag, publish log start,
 * durable commit, checkpoint, durable empty journal, clear recovery flag.
 * A failed I/O fences all further writes until external recovery. */
static inline int tx_commit(struct transaction *t,struct storage *s){
    unsigned char *b=t->scratch;unsigned n=t->n;
    if(n<1||n>TX_MAX||t->seq==UINT32_MAX)return -22;
    if (t->first >= t->jlen || n + 3 > t->jlen - t->first) return -28;
    uint32_t start = t->cursor ? t->cursor : t->first;
    unsigned wrapped = 0;
    if (start < t->first || start >= t->jlen || n + 3 > t->jlen - start) {
        start = t->first;
        wrapped = 1;
    }
    uint32_t j = t->journal + start;
    tx_zero(b,TX_BS);if(tx_write(s,j+n+1,b)||tx_write(s,j+n+2,b))return -5;
    tx_header(b,1,t->seq);unsigned at=12;
    for(unsigned k=0;k<n;k++){unsigned flags=(k?2:0)|(k+1==n?8:0)|(tx_be32(t->img[k])==JMAGIC?1:0);tx_putbe(b+at,t->target[k]);tx_putbe(b+at+4,flags);at+=8;if(!k){tx_copy(b+at,t->uuid,16);at+=16;}}
    if(tx_write(s,j,b))return -5;
    for(unsigned k=0;k<n;k++){tx_copy(b,t->img[k],TX_BS);if(tx_be32(b)==JMAGIC)tx_putbe(b,0);if(tx_write(s,j+1+k,b))return -5;}
    if(tx_flush(s))return -5;
    /* Original superblock with recovery bit set; journal afterimage already
     * has this bit set, so partial checkpoint never marks filesystem clean. */
    if(tx_read(s,0,b))return -5;tx_le32(b+1024+96,le32(b+1024+96)|4u);
    if(tx_sector(s,0,2,b)||tx_flush(s))return -5;
    if(tx_read(s,t->journal,b))return -5;tx_putbe(b+28,start);
    if(tx_sector(s,t->journal,0,b)||tx_flush(s))return -5;
    tx_zero(b,TX_BS);tx_header(b,2,t->seq);if(tx_write(s,j+n+1,b)||tx_flush(s))return -5;
    for(unsigned k=0;k<n;k++)if(tx_write(s,t->target[k],t->img[k]))return -5;
    if(tx_flush(s)||tx_read(s,t->journal,b))return -5;tx_putbe(b+24,t->seq+1);tx_putbe(b+28,0);
    if(tx_sector(s,t->journal,0,b)||tx_flush(s))return -5;
    tx_le32(t->img[0]+1024+96,0x42);if(tx_sector(s,0,2,t->img[0])||tx_flush(s))return -5;
    t->seq++;t->commits++;t->cursor=start+n+3;t->wraps+=wrapped;return 0;
}
/* Create a new regular file in root, <=128 bytes, no replace. No directory
 * growth, deletion, hardlinks or rename. All metadata fits one transaction. */
static inline int tx_create(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,const char *path,const unsigned char *data,unsigned len){
    if(t->failed||p->failed)return -5;if(!t->enabled||!p->enabled)return -30;
    if(s->fs.groups!=1)return -95; /* legacy root-only host fixture */
    if(len>128||!vf_path_ok(path))return -22;const char *prefix="/disk/";for(unsigned j=0;j<6;j++)if(path[j]!=prefix[j])return -22;
    const char *name=path+6;unsigned nl=0;while(name[nl]){if(name[nl]=='/')return -95;nl++;}if(!nl)return -22;
    if(vf_lookup(v,path)>=0)return -17;if(v->count==VF_NODES)return -28;
    int rc=tx_audit(t,s);if(rc){t->enabled=0;t->failed=1;p->enabled=0;p->failed=1;return rc;}
    unsigned char *sb=t->img[0]+1024,*gd=t->img[1],*bb=t->img[2],*ib=t->img[3],*in=t->img[4],*dir=t->img[5];
    unsigned ino=10;while(ino<s->fs.inodes&&tx_bit(ib,ino))ino++;if(ino==s->fs.inodes)return -28;
    unsigned block=0;if(len){while(block<s->fs.blocks&&tx_bit(bb,block))block++;if(block==s->fs.blocks)return -28;}
    uint32_t it=t->table+ino/16;if(tx_read(s,it,in)||tx_read(s,t->root,dir))return -5;
    unsigned pos=0,where=TX_BS,need=(8+nl+3)&~3u,span=0;
    while(pos<TX_BS){unsigned rec=le16(dir+pos+4),n=dir[pos+6];uint32_t id=le32(dir+pos);if(rec<8||rec%4||rec>TX_BS-pos||n>rec-8||id>s->fs.inodes)return -22;
        if(id&&n==nl){unsigned same=1;for(unsigned j=0;j<nl;j++)if(dir[pos+8+j]!=(unsigned char)name[j])same=0;if(same)return -17;}
        unsigned used=id?((8+n+3)&~3u):0;if(where==TX_BS&&rec-used>=need){where=pos+used;span=rec-used;if(used)tx_le16(dir+pos+4,used);}pos+=rec;
    }
    if(where==TX_BS)return -28;tx_zero(dir+where,span);tx_le32(dir+where,ino+1);tx_le16(dir+where+4,span);dir[where+6]=nl;dir[where+7]=1;tx_copy(dir+where+8,name,nl);
    unsigned char *r=in+(ino%16)*256;tx_zero(r,256);tx_le16(r,0x81a4);tx_le32(r+4,len);tx_le16(r+26,1);tx_le32(r+28,len?8:0);tx_le32(r+32,0x80000);tx_le32(r+100,t->seq);tx_le16(r+128,32);tx_le16(r+40,0xf30a);tx_le16(r+42,len?1:0);tx_le16(r+44,4);
    if(len){tx_le16(r+56,1);tx_le32(r+60,block);tx_set(bb,block);tx_le32(sb+12,le32(sb+12)-1);tx_le16(gd+12,le16(gd+12)-1);tx_zero(t->img[6],TX_BS);tx_copy(t->img[6],data,len);}
    tx_set(ib,ino);tx_le32(sb+16,le32(sb+16)-1);tx_le16(gd+14,le16(gd+14)-1);tx_le32(sb+96,0x46);
    t->target[0]=0;t->target[1]=1;t->target[2]=t->bmap;t->target[3]=t->imap;t->target[4]=it;t->target[5]=t->root;t->target[6]=block;t->n=len?7:6;
    if(tx_commit(t,s)){t->enabled=0;t->failed=1;p->enabled=0;p->failed=1;return -5;}
    int idx=vf_add(v,path,VF_REG,0,len);if(idx<0){t->enabled=0;t->failed=1;p->enabled=0;p->failed=1;return -5;}s->inode[idx]=ino+1;s->fs.free_blocks=le32(sb+12);return 0;
}
#endif
