#ifndef VM_RANGE_WRITE_H
#define VM_RANGE_WRITE_H
#include "metadata.h"

/* Range updates are independent of file length. The transaction contains only
 * touched data, modified bitmaps, the inode and (if needed) one extent leaf.
 * Mutations update the selected extent-tree path; all changes are staged
 * in the private worker workspace and published by md_finish. */
static inline int md_range_check(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned node,uint64_t size){
    if(t->failed||p->failed)return -5;
    if(!t->enabled||!p->enabled)return -30;
    if(node>=VF_NODES||!s->inode[node]||v->node[node].type!=VF_REG||md_protected_inode(s,v,node))return -30;
    if(size>ex_size_limit(&s->fs))return -27;
    if(size>INT32_MAX&&!(s->fs.ro&2))return -95;
    return 0;
}
/* A mutation holds one staged path and a leaf-sized scratch array; the
 * number of leaves in the file is not limited by this workspace. */
struct md_path {unsigned depth;unsigned char *node[EX_TREE_DEPTH+1];uint32_t block[EX_TREE_DEPTH+1];unsigned index[EX_TREE_DEPTH+1];};
static inline int md_sectors(unsigned char *raw,int64_t delta){
    int64_t n=(int64_t)le32(raw+28)+delta*8;
    if(n<0||n>UINT32_MAX)return -27;tx_le32(raw+28,(uint32_t)n);return 0;
}
static inline int md_range_load(struct transaction *t,struct storage *s,unsigned char *raw,uint32_t logical,struct md_path *path){
    struct md_runs *a=&t->runs;unsigned char *p=raw+40;
    a->n=0;a->leaf=0;path->depth=le16(p+6);path->node[0]=p;path->block[0]=0;
    if(!le16(raw+26)||(le16(raw)&0xf000)!=0x8000||path->depth>EX_TREE_DEPTH)return -95;
    for(unsigned level=0;;level++){
        unsigned depth=path->depth-level,n=le16(p+2),cap=level?EX_LEAF_EXTENTS:EX_INLINE_EXTENTS;
        if(le16(p)!=0xf30a||le16(p+4)!=cap||le16(p+6)!=depth||n>cap||(depth&&!n))return -22;
        if(!depth){
            a->n=n;
            for(unsigned i=0;i<n;i++){const unsigned char *e=p+12+12*i;a->run[i]=(struct md_run){le32(e),le32(e+8),le16(e+4)};}
            return 0;
        }
        unsigned i=0;while(i+1<n&&le32(p+12+12*(i+1))<=logical)i++;
        path->index[level]=i;uint32_t b=le32(p+16+12*i);if(!b||b>=s->fs.blocks)return -22;
        p=md_stage(t,s,b);if(!p)return t->n==TX_MAX?-28:-5;
        path->node[level+1]=p;path->block[level+1]=b;
    }
}
static inline void md_node_set(unsigned char *p,unsigned cap,unsigned depth,const unsigned char *entries,unsigned n){
    tx_zero(p,cap==EX_INLINE_EXTENTS?60:TX_BS);tx_le16(p,0xf30a);tx_le16(p+2,n);tx_le16(p+4,cap);tx_le16(p+6,depth);tx_copy(p+12,entries,n*12);
}
static inline void md_index_set(unsigned char *e,uint32_t key,uint32_t block){tx_zero(e,12);tx_le32(e,key);tx_le32(e+4,block);}
static inline void md_rekey(struct md_path *p,unsigned level,uint32_t key){
    while(level){level--;unsigned i=p->index[level];tx_le32(p->node[level]+12+12*i,key);if(i)break;}
}
static inline int md_tree_alloc(struct transaction *t,struct storage *s,unsigned ino,unsigned char *raw,uint32_t *id,unsigned char **out){
    struct ex_run r;int rc=md_alloc(t,s,(ino-1)/s->fs.ipg,1,&r);if(rc)return rc;
    *id=r.start;*out=md_stage(t,s,r.start);if(!*out)return t->n==TX_MAX?-28:-5;return md_sectors(raw,1);
}
static inline int md_tree_free(struct transaction *t,struct storage *s,unsigned char *raw,uint32_t id){
    struct tx_owner_context c={t,s};int rc=md_release_extent(&c,id,1);if(rc)return rc;return md_sectors(raw,-1);
}
/* Store edited entries at a path level; propagate splits or empty children
 * up to the inode root. All node and allocation updates share one journal. */
static inline int md_tree_store(struct transaction *t,struct storage *s,unsigned ino,unsigned char *raw,struct md_path *p,unsigned level,unsigned n){
    unsigned char *entries=&t->tree_entries[0][0];
    for(;;){
        unsigned char *node=p->node[level];unsigned cap=level?EX_LEAF_EXTENTS:EX_INLINE_EXTENTS,depth=le16(node+6);int rc;
        if(n<=cap){
            if(n||!level){md_node_set(node,cap,n?depth:0,entries,n);if(n)md_rekey(p,level,le32(entries));return 0;}
            /* An empty external node is removed, never left reachable. */
            if((rc=md_tree_free(t,s,raw,p->block[level])))return rc;
            unsigned char *parent=p->node[level-1];unsigned count=le16(parent+2),idx=p->index[level-1];
            for(unsigned i=0,k=0;i<count;i++)if(i!=idx){tx_copy(entries+k*12,parent+12+i*12,12);k++;}
            n=count-1;level--;continue;
        }
        if(!level){
            if(depth==EX_TREE_DEPTH||n>EX_LEAF_EXTENTS)return -27;
            unsigned char *child;uint32_t id;if((rc=md_tree_alloc(t,s,ino,raw,&id,&child)))return rc;
            md_node_set(child,EX_LEAF_EXTENTS,depth,entries,n);md_index_set(entries,le32(child+12),id);
            md_node_set(node,EX_INLINE_EXTENTS,depth+1,entries,1);return 0;
        }
        unsigned left=n/2;unsigned char *right;uint32_t id;
        if((rc=md_tree_alloc(t,s,ino,raw,&id,&right)))return rc;
        md_node_set(node,cap,depth,entries,left);md_node_set(right,cap,depth,entries+left*12,n-left);
        unsigned char *parent=p->node[level-1];unsigned count=le16(parent+2),idx=p->index[level-1];
        for(unsigned i=0;i<count;i++)tx_copy(entries+(i+(i>idx))*12,parent+12+i*12,12);
        md_index_set(entries+idx*12,le32(node+12),p->block[level]);md_index_set(entries+(idx+1)*12,le32(right+12),id);
        n=count+1;level--;
    }
}
static inline int md_tree_collapse(struct transaction *t,struct storage *s,unsigned char *raw){
    unsigned char *root=raw+40;
    while(le16(root+6)&&le16(root+2)==1){
        uint32_t id=le32(root+16);unsigned char *child=md_stage(t,s,id);if(!child)return t->n==TX_MAX?-28:-5;
        unsigned n=le16(child+2),depth=le16(child+6);if(n>EX_INLINE_EXTENTS)break;
        md_node_set(root,EX_INLINE_EXTENTS,depth,child+12,n);
        int rc=md_tree_free(t,s,raw,id);if(rc)return rc;
    }return 0;
}
static inline int md_range_store(struct transaction *t,struct storage *s,unsigned ino,unsigned char *raw,struct md_path *path){
    struct md_runs *a=&t->runs;
    for(unsigned i=0;i<a->n;i++){
        unsigned char *e=t->tree_entries[i];const struct md_run *r=&a->run[i];tx_zero(e,12);tx_le32(e,r->logical);tx_le16(e+4,r->count);tx_le32(e+8,r->physical);
    }
    int rc=md_tree_store(t,s,ino,raw,path,path->depth,a->n);if(rc)return rc;
    return md_tree_collapse(t,s,raw);
}
static inline unsigned md_range_index(const struct md_runs *a,uint32_t logical){
    unsigned i=0;while(i<a->n&&(uint64_t)a->run[i].logical+a->run[i].count<=logical)i++;return i;
}
static inline void md_range_erase(struct md_runs *a,unsigned i){
    for(unsigned k=i+1;k<a->n;k++)a->run[k-1]=a->run[k];a->n--;
}
static inline int md_range_insert(struct md_runs *a,unsigned i,struct md_run r){
    if(a->n>=EX_LEAF_EXTENTS+2)return -28;
    for(unsigned k=a->n;k>i;k--)a->run[k]=a->run[k-1];a->run[i]=r;a->n++;return 0;
}
static inline int md_range_merge(struct md_run *a,const struct md_run *b){
    if((uint64_t)a->logical+a->count!=b->logical||a->physical+a->count!=b->physical||a->count+b->count>32768)return 0;
    a->count+=b->count;return 1;
}
static inline int md_range_add(struct md_runs *a,unsigned i,uint32_t logical,uint32_t block){
    struct md_run r={logical,block,1};
    if(i&&md_range_merge(&a->run[i-1],&r)){
        if(i<a->n&&md_range_merge(&a->run[i-1],&a->run[i]))md_range_erase(a,i);
        return 0;
    }
    if(i<a->n&&md_range_merge(&r,&a->run[i])){a->run[i]=r;return 0;}
    return md_range_insert(a,i,r);
}
static inline int md_range_free(struct transaction *t,struct storage *s,unsigned i,uint32_t logical){
    struct md_runs *a=&t->runs;struct md_run r=a->run[i];unsigned before=logical-r.logical,after=r.count-before-1;
    struct tx_owner_context c={t,s};int rc=md_release_extent(&c,r.physical+before,1);if(rc)return rc;
    if(before){a->run[i].count=before;if(after)return md_range_insert(a,i+1,(struct md_run){logical+1,r.physical+before+1,after});}
    else if(after)a->run[i]=(struct md_run){logical+1,r.physical+1,after};
    else md_range_erase(a,i);
    return 0;
}
/* Stage one edited data block. Zeroed blocks become holes; untouched bytes
 * in an allocated block are preserved. No stale free-block data is exposed. */
static inline int md_range_edit(struct transaction *t,struct storage *s,unsigned ino,unsigned char *raw,uint32_t logical,unsigned at,const unsigned char *data,unsigned n){
    struct md_path path;int rc=md_range_load(t,s,raw,logical,&path);if(rc)return rc;
    struct md_runs *a=&t->runs;unsigned i=md_range_index(a,logical);
    unsigned present=i<a->n&&a->run[i].logical<=logical;
    unsigned char *out=t->raw;
    if(present){out=md_stage(t,s,a->run[i].physical+logical-a->run[i].logical);if(!out)return t->n==TX_MAX?-28:-5;}
    else tx_zero(out,TX_BS);
    if(data)tx_copy(out+at,data,n);else tx_zero(out+at,n);
    unsigned nonzero=0;for(unsigned j=0;j<TX_BS;j++)if(out[j]){nonzero=1;break;}
    if(present){
        if(nonzero)return 0;
        if((rc=md_range_free(t,s,i,logical))||(rc=md_sectors(raw,-1)))return rc;
    }else{
        if(!nonzero)return 0;
        struct ex_run run;if((rc=md_alloc(t,s,(ino-1)/s->fs.ipg,1,&run)))return rc;
        unsigned char *block=md_stage(t,s,run.start);if(!block)return t->n==TX_MAX?-28:-5;
        tx_copy(block,out,TX_BS);if((rc=md_range_add(a,i,logical,run.start))||(rc=md_sectors(raw,1)))return rc;
    }
    return md_range_store(t,s,ino,raw,&path);
}
static inline int md_range_tail(struct transaction *t,struct storage *s,unsigned ino,unsigned char *raw,uint64_t eof){
    unsigned rem=eof%TX_BS;if(!rem)return 0;
    return md_range_edit(t,s,ino,raw,(uint32_t)(eof/TX_BS),rem,0,TX_BS-rem);
}
static inline void md_range_size(struct transaction *t,unsigned char *raw,uint64_t size){
    tx_le32(raw+4,(uint32_t)size);tx_le32(raw+108,(uint32_t)(size>>32));md_stamp(t,raw,0);
}
static inline int md_write_range(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned node,uint64_t off,const unsigned char *data,unsigned n){
    uint64_t limit=ex_size_limit(&s->fs);if(off>limit||n>limit-off||n>MD_LIMIT)return -27;
    uint64_t old=node<VF_NODES?v->node[node].size:0,size=off+n;if(size<old)size=old;
    int rc=md_range_check(t,s,v,p,node,size);if(rc||!n)return rc;
    if((rc=md_start(t,s,p)))return rc;
    unsigned ino=s->inode[node];unsigned char *raw=md_raw(t,s,ino);if(!raw)return -5;
    if(ex_raw_size(raw)!=old)return -22;
    if(size>old&&(rc=md_range_tail(t,s,ino,raw,old)))return rc;
    while(n){unsigned at=off%TX_BS,k=TX_BS-at;if(k>n)k=n;
        rc=md_range_edit(t,s,ino,raw,(uint32_t)(off/TX_BS),at,data,k);if(rc)return rc;
        off+=k;data+=k;n-=k;
    }
    md_range_size(t,raw,size);if((rc=md_finish(t,s,p)))return rc;
    md_update_size(s,v,ino,size);return 0;
}
static inline int md_resize_once(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned node,uint64_t size,unsigned bounded){
    int rc=md_range_check(t,s,v,p,node,size);if(rc)return rc;
    uint64_t old=v->node[node].size;if(old==size)return 0;
    if((rc=md_start(t,s,p)))return rc;
    unsigned ino=s->inode[node];unsigned char *raw=md_raw(t,s,ino);if(!raw)return -5;
    if(ex_raw_size(raw)!=old)return -22;
    if(size<old){
        uint64_t keep=(size+TX_BS-1)/TX_BS;
        for(;;){
            struct md_path path;if((rc=md_range_load(t,s,raw,UINT32_MAX-1,&path)))return rc;
            struct md_runs *a=&t->runs;if(!a->n)break;unsigned changed=0;
            for(unsigned i=a->n;i>0;i--){struct md_run *r=&a->run[i-1];uint64_t end=(uint64_t)r->logical+r->count;
                if(end<=keep)break;
                unsigned left=keep>r->logical?(unsigned)(keep-r->logical):0;
                if(bounded){
                    /* A retry commits at most one trailing physical group.
                     * Leave an internally consistent intermediate EOF. */
                    uint32_t last=r->physical+r->count-1,base=last/s->fs.bpg*s->fs.bpg;
                    if(base>r->physical+left)left=base-r->physical;
                    if(left||i>1||path.depth){uint64_t intermediate=((uint64_t)r->logical+left)*TX_BS;if(intermediate>size)size=intermediate;}
                }
                struct tx_owner_context c={t,s};unsigned removed=r->count-left;
                if((rc=md_release_extent(&c,r->physical+left,removed))||(rc=md_sectors(raw,-(int64_t)removed)))return rc;
                changed=1;if(left)r->count=left;else a->n--;
                if(bounded||left)break;
            }
            if(!changed)break;
            if((rc=md_range_store(t,s,ino,raw,&path)))return rc;
            if(bounded)break;
        }
    }
    if((rc=md_range_tail(t,s,ino,raw,size<old?size:old)))return rc;
    md_range_size(t,raw,size);if((rc=md_finish(t,s,p)))return rc;
    md_update_size(s,v,ino,size);return 0;
}
static inline int md_resize(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned node,uint64_t size){
    int rc=md_resize_once(t,s,v,p,node,size,0);
    if((rc!=-28&&!(rc==-5&&t->n==TX_MAX))||t->failed||p->failed||node>=VF_NODES||size>=v->node[node].size)return rc;
    while(v->node[node].size>size){uint64_t before=v->node[node].size;
        rc=md_resize_once(t,s,v,p,node,size,1);if(rc)return rc;if(v->node[node].size>=before)return -5;
    }return 0;
}
/* Large copy visits only allocated runs, not logical holes. It is a sequence
 * of committed writes; a power loss can leave a valid partial destination,
 * just as a userspace cp. The caller provides one fixed-size staging buffer. */
struct md_copy_ctx {struct transaction *t;struct storage *s;struct vf_fs *v;struct persist *p;unsigned source,dest;unsigned char *buffer;uint64_t size;};
static inline int md_copy_visit(void *ctx,uint64_t logical,uint32_t block,unsigned len){
    struct md_copy_ctx *c=ctx;(void)block;if(logical==EX_TREE_META)return 0;
    uint64_t off=logical*TX_BS,end=off+(uint64_t)len*TX_BS;if(end>c->size)end=c->size;
    while(off<end){unsigned n=end-off>MD_LIMIT?MD_LIMIT:(unsigned)(end-off);int rc=storage_read(c->s,c->source,off,c->buffer,n);if(rc)return rc;
        rc=md_write_range(c->t,c->s,c->v,c->p,c->dest,off,c->buffer,n);if(rc)return rc;off+=n;
    }return 0;
}
static inline int md_copy_stream(struct transaction *t,struct storage *s,struct vf_fs *v,struct persist *p,unsigned source,const char *dest,unsigned char *buffer){
    if(source>=VF_NODES||!s->inode[source]||v->node[source].type!=VF_REG)return -22;
    struct ex_inode inode;int rc=ex_inode_get(&s->fs,s->inode[source],&inode);if(rc)return rc;
    if((rc=md_operation(t,s,v,p,MD_CREATE,dest,0,buffer,0)))return rc;
    int node=vf_lookup(v,dest);if(node<0)return md_fence(t,p,-5);
    struct md_copy_ctx c={t,s,v,p,source,(unsigned)node,buffer,inode.size};unsigned char scratch[TX_BS];unsigned total;
    rc=ex_walk_tree(&s->fs,inode.extent,inode.size,scratch,md_copy_visit,&c,&total);
    if(!rc)rc=md_resize(t,s,v,p,(unsigned)node,inode.size);if(!rc)return 0;
    if(!t->failed&&!p->failed){int cleanup=md_operation(t,s,v,p,MD_UNLINK,dest,0,buffer,0);if(cleanup)return cleanup;}
    return rc;
}
#endif
