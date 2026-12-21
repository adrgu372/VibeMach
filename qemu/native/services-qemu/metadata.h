#ifndef VM_METADATA_H
#define VM_METADATA_H
#include "recovery.h"
#include "extent-run.h"
#include "abi/storage_limits.h"
#define MD_LIMIT VM_EXT4_MUTATION_LIMIT
enum md_op {MD_CREATE,MD_MKDIR,MD_UNLINK,MD_RMDIR,MD_COPY,MD_RENAME,MD_REPLACE,MD_LINK,MD_SYMLINK};
static inline void md_clear(unsigned char *p,unsigned b){p[b/8]&=(unsigned char)~(1u<<(b%8));}
static inline unsigned char *md_stage(struct transaction *t,struct storage *s,uint32_t block){
    for(unsigned i=0;i<t->n;i++)if(t->target[i]==block)return t->img[i];
    if(t->n==TX_MAX||tx_read(s,block,t->img[t->n]))return 0;
    t->target[t->n]=block;return t->img[t->n++];
}
static inline int md_fence(struct transaction *t,struct persist *p,int r){t->enabled=p->enabled=0;t->failed=p->failed=1;return r;}
static inline int md_start(struct transaction *t,struct storage *s,struct persist *p){
    if(t->failed||p->failed)return -5;if(!t->enabled||!p->enabled)return -30;
    t->n=0;
    if(!md_stage(t,s,0)||!md_stage(t,s,1)||!md_stage(t,s,t->bmap)||!md_stage(t,s,t->imap))return md_fence(t,p,-5);
    return 0;
}
static inline unsigned char *md_gd(struct transaction *t,struct storage *s,unsigned g){unsigned char *b=md_stage(t,s,1+g/128);return b?b+(g%128)*32:0;}
static inline int md_desc(struct transaction *t,struct storage *s,unsigned g,unsigned char gd[32],struct rw_group *a){
    uint32_t b=1+g/128;for(unsigned i=0;i<t->n;i++)if(t->target[i]==b){tx_copy(gd,t->img[i]+(g%128)*32,32);return rw_group_get(&s->fs,s->fs.ro&1,g,gd,a);}
    return tx_descriptor(s,g,gd,a);
}
static inline int md_count(struct transaction *t,struct storage *s,unsigned group,unsigned sb,unsigned gd,int delta){unsigned char *p=t->img[0]+1024,*g=md_gd(t,s,group);if(!g)return -28;tx_le32(p+sb,le32(p+sb)+delta);tx_le16(g+gd,le16(g+gd)+delta);return 0;}
/* Files prefer their parent group; directories prefer a group with fewer
 * directories. Fall back to other groups when their inode bitmap fills. */
static inline int64_t md_inode(struct transaction *t,struct storage *s,unsigned parent,unsigned dir){
    struct ex_fs *f=&s->fs;unsigned preferred=(parent-1)/f->ipg;unsigned char gd[32];struct rw_group a;int rc;
    if(dir){unsigned min=65536;for(unsigned g=0;g<f->groups;g++){if((rc=md_desc(t,s,g,gd,&a)))return rc;if(le16(gd+14)&&le16(gd+16)<min){min=le16(gd+16);preferred=g;}}}
    for(unsigned k=0;k<f->groups;k++){
        unsigned g=(preferred+k)%f->groups;if((rc=md_desc(t,s,g,gd,&a)))return rc;if(!le16(gd+14))continue;
        unsigned char *ib=md_stage(t,s,a.imap);if(!ib)return -28;
        for(unsigned i=g?0:10;i<f->ipg;i++)if(!tx_bit(ib,i)){tx_set(ib,i);if((rc=md_count(t,s,g,16,14,-1)))return rc;return (int64_t)g*f->ipg+i+1;}
        return -22;
    }return -28;
}
static inline unsigned char *md_raw(struct transaction *t,struct storage *s,unsigned ino){if(!ino||ino>s->fs.inodes)return 0;unsigned g=(ino-1)/s->fs.ipg,i=(ino-1)%s->fs.ipg;unsigned char gd[32];struct rw_group a;if(md_desc(t,s,g,gd,&a))return 0;unsigned char *b=md_stage(t,s,a.table+i/16);return b?b+(i%16)*256:0;}
static inline int md_alloc(struct transaction *t,struct storage *s,unsigned preferred,unsigned wanted,struct ex_run *out){
    struct ex_fs *f=&s->fs;unsigned char gd[32];struct rw_group a;int rc;
    for(unsigned k=0;k<f->groups;k++){
        unsigned g=(preferred+k)%f->groups;if((rc=md_desc(t,s,g,gd,&a)))return rc;if(!le16(gd+12))continue;
        unsigned char *bb=md_stage(t,s,a.bmap);if(!bb)return -28;
        struct ex_run run=ex_pick_run(bb,0,a.end-a.start,wanted);if(!run.blocks||run.blocks>le16(gd+12))return -22;
        for(unsigned j=0;j<run.blocks;j++)tx_set(bb,run.start+j);
        if((rc=md_count(t,s,g,12,12,-(int)run.blocks)))return rc;run.start+=a.start;*out=run;return 0;
    }return -28;
}
static inline int md_parent(struct vf_fs *v,const char *path,const char **name){
    if(!vf_path_ok(path))return -22;const char *pre="/disk/";for(unsigned i=0;i<6;i++)if(path[i]!=pre[i])return -30;
    unsigned n=0,last=0;char parent[VF_PATH];while(path[n]){if(path[n]=='/')last=n;parent[n]=path[n];n++;}parent[last]=0;*name=path+last+1;
    int idx=vf_lookup(v,parent);if(idx<0)return idx;return v->node[idx].type==VF_DIR?idx:-20;
}
static inline unsigned char *md_dir(struct transaction *t,struct storage *s,unsigned ino){
    unsigned char *r=md_raw(t,s,ino);if(!r||(le16(r)&0xf000)!=0x4000||le32(r+4)!=TX_BS||le16(r+42)!=1||le32(r+52)||le16(r+56)!=1)return 0;
    return md_stage(t,s,le32(r+60));
}
static inline int md_record(const unsigned char *d,unsigned pos,unsigned *rec,unsigned *len){if(pos>TX_BS-8)return 0;*rec=le16(d+pos+4);*len=d[pos+6];return *rec>=8&&*rec%4==0&&*rec<=TX_BS-pos&&*len<=*rec-8;}
static inline int md_find(unsigned char *d,const char *name,unsigned *at,unsigned *prev){unsigned nl=0;while(name[nl])nl++;*prev=TX_BS;for(unsigned pos=0;pos<TX_BS;){unsigned rec,n;if(!md_record(d,pos,&rec,&n))return -22;unsigned same=n==nl&&le32(d+pos);for(unsigned j=0;j<nl&&same;j++)if(d[pos+8+j]!=(unsigned char)name[j])same=0;if(same){*at=pos;return 0;}*prev=pos;pos+=rec;}return -2;}
static inline void md_entry(unsigned char *d,unsigned span,unsigned ino,const char *name,unsigned type){unsigned nl=0;while(name[nl])nl++;tx_zero(d,span);tx_le32(d,ino);tx_le16(d+4,span);d[6]=nl;d[7]=type;tx_copy(d+8,name,nl);}
static inline int md_insert(unsigned char *d,const char *name,unsigned ino,unsigned type){
    unsigned at,prev;int rc=md_find(d,name,&at,&prev);if(rc!=-2)return rc?rc:-17;
    unsigned nl=0;while(name[nl])nl++;unsigned need=(8+nl+3)&~3u;
    for(unsigned pos=0;pos<TX_BS;){unsigned rec,n;if(!md_record(d,pos,&rec,&n))return -22;unsigned used=le32(d+pos)?(8+n+3)&~3u:0;if(rec-used>=need){if(used)tx_le16(d+pos+4,used);md_entry(d+pos+used,rec-used,ino,name,type);return 0;}pos+=rec;}return -28;
}
static inline int md_remove(unsigned char *d,const char *name,unsigned ino){unsigned at,prev;int rc=md_find(d,name,&at,&prev);if(rc)return rc;if(le32(d+at)!=ino)return -22;unsigned rec=le16(d+at+4);if(prev!=TX_BS){tx_le16(d+prev+4,le16(d+prev+4)+rec);tx_zero(d+at,rec);}else{tx_zero(d+at,rec);tx_le16(d+at+4,rec);}return 0;}
static inline int md_release_extent(void *ctx,uint32_t start,unsigned len){
    struct tx_owner_context *c=ctx;struct transaction *t=c->t;struct storage *s=c->s;
    while(len){unsigned g=start/s->fs.bpg;unsigned char gd[32];struct rw_group layout;int rc=md_desc(t,s,g,gd,&layout);if(rc)return rc;const struct rw_group *a=&layout;unsigned n=a->end-start;if(n>len)n=len;
        unsigned char *bb=md_stage(t,s,a->bmap);if(!bb)return -5;
        for(unsigned k=0;k<n;k++){if(!tx_bit(bb,start-a->start+k)||rw_metadata(a,start+k))return -22;md_clear(bb,start-a->start+k);}
        if((rc=md_count(t,s,g,12,12,(int)n)))return rc;start+=n;len-=n;
    }return 0;
}
static inline int md_free_data(struct transaction *t,struct storage *s,unsigned char *r){
    unsigned allocated;
    struct tx_owner_context context={t,s};
    int rc=ex_walk_written(&s->fs,r+40,ex_raw_size(r),t->scratch,md_release_extent,&context,&allocated);
    if(rc)return rc;
    if((uint64_t)allocated*8!=le32(r+28))return -22;
    tx_zero(r+40,60);tx_le16(r+40,0xf30a);tx_le16(r+44,4);tx_le32(r+28,0);return 0;
}
static inline int md_zero_block(const unsigned char *data, unsigned len, unsigned logical) {
    unsigned offset = logical * TX_BS;
    unsigned count = len - offset;
    if (count > TX_BS) count = TX_BS;
    for (unsigned i = 0; i < count; i++) if (data[offset + i]) return 0;
    return 1;
}

static inline int md_data(struct transaction *t, struct storage *s, unsigned char *r,
                          const unsigned char *data, unsigned len, unsigned dir,
                          unsigned ino, unsigned parent) {
    unsigned count = (len + TX_BS - 1) / TX_BS;
    tx_le32(r + 4, len);tx_le32(r+108,0);
    unsigned logical = 0, extents = 0, allocated = 0;
    unsigned char *runs = t->scratch;
    tx_zero(runs, TX_BS);
    while (logical < count) {
        if (!dir && md_zero_block(data, len, logical)) { logical++; continue; }
        if (extents == EX_LEAF_EXTENTS) return -28;
        unsigned limit = logical + 1;
        while (limit < count && (dir || !md_zero_block(data, len, limit))) limit++;
        struct ex_run run;int rc=md_alloc(t,s,(ino-1)/s->fs.ipg,limit-logical,&run);
        if(rc)return rc;
        unsigned char *extent = runs + 12 + extents * 12;
        tx_le32(extent, logical);
        tx_le16(extent + 4, run.blocks);
        tx_le32(extent + 8, run.start);
        extents++;
        for (unsigned j = 0; j < run.blocks; j++, logical++) {
            unsigned block = run.start + j;
            unsigned char *out = md_stage(t, s, block);
            if (!out) return -5;
            tx_zero(out, TX_BS);
            if (dir) {
                md_entry(out, 12, ino, ".", 2);
                md_entry(out + 12, TX_BS - 12, parent, "..", 2);
            } else {
                unsigned n = len - logical * TX_BS;
                if (n > TX_BS) n = TX_BS;
                tx_copy(out, data + logical * TX_BS, n);
            }
        }
        allocated += run.blocks;
    }
    tx_zero(r + 40, 60);
    tx_le16(r + 40, 0xf30a);
    tx_le16(r + 44, EX_INLINE_EXTENTS);
    if (extents <= EX_INLINE_EXTENTS) {
        tx_le16(r + 42, extents);
        tx_copy(r + 52, runs + 12, extents * 12);
    } else {
        /* Allocate the leaf only after all data extents are reserved. It is
         * journaled with its inode and bitmap, and counted in i_blocks. */
        struct ex_run leaf;int rc=md_alloc(t,s,(ino-1)/s->fs.ipg,1,&leaf);
        if(rc)return rc;
        unsigned char *out = md_stage(t, s, leaf.start);
        if (!out) return -5;
        tx_le16(runs, 0xf30a);
        tx_le16(runs + 2, extents);
        tx_le16(runs + 4, EX_LEAF_EXTENTS);
        tx_copy(out, runs, TX_BS);
        tx_le16(r + 42, 1);
        tx_le16(r + 46, 1);
        tx_le32(r + 52, le32(runs + 12));
        tx_le32(r + 56, leaf.start);
        allocated++;
    }
    tx_le32(r + 28, allocated * (TX_BS / BLOCK_SECTOR_SIZE));
    return 0;
}
static inline void md_stamp(struct transaction *t, unsigned char *inode, int created) {
    uint32_t seconds = t->wall_seconds;
    unsigned extra = le16(inode + 128), epoch = seconds > INT32_MAX;
    tx_le32(inode + 12, seconds);
    tx_le32(inode + 16, seconds);
    if (extra >= 8) tx_le32(inode + 132, epoch);
    if (extra >= 12) tx_le32(inode + 136, epoch);
    if (created) {
        tx_le32(inode + 8, seconds);
        if (extra >= 16) tx_le32(inode + 140, epoch);
    }
}
static inline int md_finish(struct transaction *t,struct storage *s,struct persist *p){tx_le32(t->img[0]+1120,0x46);if(tx_commit(t,s))return md_fence(t,p,-5);s->fs.free_blocks=le32(t->img[0]+1036);return 0;}
static inline int md_protected(const char *p){return vf_eq(p,PERSIST_PATH)||vf_eq(p,"/disk/lost+found")||vf_eq(p,"/disk/bin")||vf_eq(p,"/disk/bin/hello")||vf_eq(p,"/disk/hello.txt")||vf_eq(p,"/disk/pattern.bin");}
/* Namespace aliases share one inode and cached size. Protect the fixture
 * files by inode as well as by name, including aliases made externally. */
static inline int md_protected_inode(const struct storage *s,const struct vf_fs *v,unsigned node){
    if(node>=VF_NODES||!s->inode[node])return 0;
    for(unsigned i=0;i<v->count;i++)if(s->inode[i]==s->inode[node]&&md_protected(v->node[i].path))return 1;
    return 0;
}
static inline void md_update_size(struct storage *s,struct vf_fs *v,unsigned ino,uint64_t size){
    for(unsigned i=0;i<v->count;i++)if(s->inode[i]==ino&&v->node[i].type==VF_REG)v->node[i].size=size;
}
static inline void md_ctime(struct transaction *t,unsigned char *r){
    tx_le32(r+12,t->wall_seconds);if(le16(r+128)>=8)tx_le32(r+132,t->wall_seconds>INT32_MAX);
}
/* The filesystem worker owns the transaction. Reject unlink/replace with live descriptors.
 * Bounded atomic payload, single-block directories, regular rename
 * without replacement, regular hardlinks, no directory rename. */
static inline int md_operation_mode(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned op,const char *path,const char *other,const unsigned char *data,unsigned len,unsigned mode,unsigned owner){
    if(owner>65535||mode>0777||(owner&&op!=MD_CREATE&&op!=MD_MKDIR))return -22;
    if(t->failed||p->failed)return -5;if(!t->enabled||!p->enabled)return -30;
    if(op>MD_SYMLINK||len>MD_LIMIT)return -22;
    if(op==MD_SYMLINK){if(!len||len>VF_SYMLINK_MAX||!data)return -22;for(unsigned i=0;i<len;i++)if(!data[i])return -22;}
    const char *name=0,*name2=0;int parent=md_parent(v,path,&name),idx=vf_lookup(v,path),parent2=-1,idx2=-1;
    if(parent<0)return parent;if((md_protected(path)||(idx>=0&&md_protected_inode(s,v,(unsigned)idx)))&&op!=MD_COPY)return -30;
    if(op==MD_COPY||op==MD_RENAME||op==MD_LINK){parent2=md_parent(v,other,&name2);if(parent2<0)return parent2;if(md_protected(other))return -30;idx2=vf_lookup(v,other);if(idx2>=0)return -17;}
    unsigned creating=op==MD_CREATE||op==MD_MKDIR||op==MD_COPY||op==MD_SYMLINK,dir=op==MD_MKDIR||op==MD_RMDIR;
    if(op==MD_CREATE||op==MD_MKDIR||op==MD_SYMLINK){if(idx>=0)return -17;}else{if(idx<0)return idx;if(!s->inode[idx])return -30;unsigned type=v->node[idx].type;if(op==MD_RMDIR){if(type!=VF_DIR)return -20;unsigned k=0;while(path[k])k++;for(unsigned i=0;i<v->count;i++){if(!v->node[i].type)continue;unsigned j=0;while(j<k&&v->node[i].path[j]==path[j])j++;if(j==k&&v->node[i].path[j]=='/')return -39;}}else if(type!=VF_REG&&!(type==VF_LNK&&(op==MD_UNLINK||op==MD_RENAME)))return -21;}
    if(creating||op==MD_LINK){unsigned k=0;while(k<v->count&&v->node[k].type)k++;if(k==VF_NODES)return -28;}
    if(op==MD_COPY){if(len!=v->node[idx].size)return -22;if(len>MD_LIMIT)return -27;/* caller read source into separate scratch */}
    int rc=md_start(t,s,p);if(rc)return rc;
    unsigned parentino=s->inode[parent],ino=idx<0?0:s->inode[idx];unsigned char *d=md_dir(t,s,parentino);if(!d)return -95;
    if(creating){
        if(op==MD_COPY){parentino=s->inode[parent2];d=md_dir(t,s,parentino);if(!d)return -95;name=name2;path=other;}
        int64_t newino=md_inode(t,s,parentino,dir);if(newino<0)return newino;ino=newino;
        unsigned char *r=md_raw(t,s,ino);if(!r)return -5;tx_zero(r,256);tx_le16(r,dir?0x41ed:op==MD_SYMLINK?0xa1ff:(0x8000|mode));tx_le16(r+2,owner);tx_le16(r+24,owner);tx_le16(r+26,dir?2:1);tx_le32(r+32,0x80000);tx_le32(r+100,t->seq);tx_le16(r+128,32);tx_le16(r+40,0xf30a);tx_le16(r+44,4);md_stamp(t,r,1);
        if((rc=md_insert(d,name,ino,dir?2:op==MD_SYMLINK?7:1)))return rc;
        if(dir){unsigned char *pr=md_raw(t,s,parentino);if(!pr||le16(pr+26)==65535)return -95;tx_le16(pr+26,le16(pr+26)+1);unsigned char *gd=md_gd(t,s,(ino-1)/s->fs.ipg);if(!gd)return -28;tx_le16(gd+16,le16(gd+16)+1);len=TX_BS;}
        if(op==MD_SYMLINK){tx_zero(r+40,60);tx_copy(r+40,data,len);tx_le32(r+32,0);tx_le32(r+4,len);}
        else if((rc=md_data(t,s,r,data,len,dir,ino,parentino)))return rc;
        if((rc=md_finish(t,s,p)))return rc;int n=vf_add(v,path,dir?VF_DIR:op==MD_SYMLINK?VF_LNK:VF_REG,0,dir?0:len);if(n<0)return md_fence(t,p,-5);s->inode[n]=ino;
        if(op==MD_SYMLINK){tx_copy(v->node[n].link,data,len);v->node[n].link[len]=0;}return 0;
    }
    unsigned char *r=md_raw(t,s,ino);if(!r)return -5;
    unsigned links=le16(r+26);if(dir?links!=2:!links)return -95;
    if(op==MD_LINK){
        if(links>=65000)return -31;
        unsigned char *dest=md_dir(t,s,s->inode[parent2]);if(!dest)return -95;
        if((rc=md_insert(dest,name2,ino,1)))return rc;
        tx_le16(r+26,links+1);md_ctime(t,r);
        if((rc=md_finish(t,s,p)))return rc;
        int n=vf_add(v,other,VF_REG,0,v->node[idx].size);if(n<0)return md_fence(t,p,-5);s->inode[n]=ino;return 0;
    }
    if(op==MD_RENAME){unsigned char *d2=md_dir(t,s,s->inode[parent2]);if(!d2)return -95;if((rc=md_remove(d,name,ino))||(rc=md_insert(d2,name2,ino,v->node[idx].type==VF_LNK?7:1)))return rc;if((rc=md_finish(t,s,p)))return rc;unsigned k=0;do{v->node[idx].path[k]=other[k];}while(other[k++]);return 0;}
    if(op==MD_REPLACE){md_stamp(t,r,0);if((rc=md_free_data(t,s,r))||(rc=md_data(t,s,r,data,len,0,ino,parentino)))return rc;if((rc=md_finish(t,s,p)))return rc;md_update_size(s,v,ino,len);return 0;}
    if(op!=MD_UNLINK&&op!=MD_RMDIR)return -22;
    if(dir){/* Check actual directory, not just cached children. */unsigned char *child=md_dir(t,s,ino);if(!child)return -95;unsigned at,prev;if(md_find(child,".",&at,&prev)||le32(child+at)!=ino||md_find(child,"..",&at,&prev)||le32(child+at)!=parentino)return -22;unsigned entries=0;for(unsigned pos=0;pos<TX_BS;){unsigned rec,n;if(!md_record(child,pos,&rec,&n))return -22;if(le32(child+pos))entries++;pos+=rec;}if(entries!=2)return -39;
        unsigned char *pr=md_raw(t,s,parentino),*gd=md_gd(t,s,(ino-1)/s->fs.ipg);if(!pr||!gd||le16(pr+26)<3||!le16(gd+16))return -22;tx_le16(pr+26,le16(pr+26)-1);tx_le16(gd+16,le16(gd+16)-1);}
    if((rc=md_remove(d,name,ino)))return rc;
    if(!dir&&links>1){
        tx_le16(r+26,links-1);md_ctime(t,r);if((rc=md_finish(t,s,p)))return rc;
        tx_zero(&v->node[idx],sizeof(v->node[idx]));s->inode[idx]=0;return 0;
    }
    if(v->node[idx].type!=VF_LNK&&(rc=md_free_data(t,s,r)))return rc;
    unsigned g=(ino-1)/s->fs.ipg;unsigned char desc[32];struct rw_group a;if((rc=md_desc(t,s,g,desc,&a)))return rc;unsigned char *ib=md_stage(t,s,a.imap);if(!ib||!tx_bit(ib,(ino-1)%s->fs.ipg))return -22;
    tx_zero(r,256);md_clear(ib,(ino-1)%s->fs.ipg);if((rc=md_count(t,s,g,16,14,1)))return rc;if((rc=md_finish(t,s,p)))return rc;
    tx_zero(&v->node[idx],sizeof(v->node[idx]));s->inode[idx]=0;return 0;
}
/* Historical VFS calls retain fixed metadata. POSIX create uses the explicit
 * variant so mode and uid/gid reach the journal in the same transaction. */
static inline int md_operation(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned op,const char *path,const char *other,const unsigned char *data,unsigned len){
    return md_operation_mode(t,s,v,p,op,path,other,data,len,0644,0);
}
/* Single-user POSIX metadata operation, not a bypass for protected native files. */
static inline int md_chmod(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned node,unsigned mode){
    if(mode>0777||node>=VF_NODES)return -22;
    if(t->failed||p->failed)return -5;
    if(!t->enabled||!p->enabled||!s->inode[node]||md_protected_inode(s,v,node))return -30;
    struct ex_inode old;int rc=ex_inode_get(&s->fs,s->inode[node],&old);if(rc)return rc;
    if(old.uid!=1000)return -1;
    if(v->node[node].type!=VF_REG)return -95;
    rc=md_start(t,s,p);if(rc)return rc;
    unsigned char *r=md_raw(t,s,s->inode[node]);if(!r)return -5;
    tx_le16(r,(old.mode&0xf000)|mode);md_ctime(t,r);return md_finish(t,s,p);
}
#endif
