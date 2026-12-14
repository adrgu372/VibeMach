#ifndef VM_EXTENT_TREE_H
#define VM_EXTENT_TREE_H
#include "ext4ro.h"

#define EX_INLINE_EXTENTS 4u
#define EX_LEAF_EXTENTS ((4096u - 12u) / 12u)
#define EX_TREE_DEPTH 5u
#define EX_TREE_META UINT64_MAX
/* Walk a standard written extent tree, retaining only a single disk block
 * of scratch. Re-read parent nodes after descent. Depth and key bounds are
 * checked on every edge; the audit visitor checks physical ownership. */
typedef int (*ex_tree_visit)(void *, uint64_t, uint32_t, unsigned);
typedef int (*ex_extent_visit)(void *, uint32_t, unsigned);
struct ex_walk {struct ex_fs *f;unsigned char *scratch;ex_tree_visit visit;void *ctx;uint64_t total;};
static inline int ex_walk_add(struct ex_walk *w,uint64_t logical,uint32_t block,unsigned len){
    if(!block||block>=w->f->blocks||len>w->f->blocks-block||len>w->f->blocks-w->total)return -22;
    int rc=w->visit(w->ctx,logical,block,len);if(rc)return rc;w->total+=len;return 0;
}
static inline int ex_walk_node(struct ex_walk *w,const unsigned char *root,uint32_t block,unsigned depth,uint64_t lower,uint64_t upper){
    const unsigned char *p=root;unsigned cap=block?EX_LEAF_EXTENTS:EX_INLINE_EXTENTS;
    if(block){if(ex_read(w->f,(uint64_t)block*4096,w->scratch,4096))return -5;p=w->scratch;}
    unsigned n=le16(p+2);
    if(le16(p)!=0xf30a||le16(p+4)!=cap||le16(p+6)!=depth||n>cap||((block||depth)&&!n))return -22;
    if(block&&le32(p+12)!=lower)return -22;
    uint64_t end=lower;
    for(unsigned i=0;i<n;i++){
        /* A descendant may have overwritten scratch. Root always lives in
         * the caller's independent inode buffer. */
        if(i&&block&&depth&&ex_read(w->f,(uint64_t)block*4096,w->scratch,4096))return -5;
        const unsigned char *e=p+12+i*12;uint32_t key=le32(e);
        if(key<end||key>=upper)return -22;
        if(depth){
            uint64_t next=i+1<n?le32(e+12):upper;
            if(next<=key||next>upper||le16(e+8)||le16(e+10))return -22;
            uint32_t child=le32(e+4);int rc=ex_walk_add(w,EX_TREE_META,child,1);if(rc)return rc;
            rc=ex_walk_node(w,root,child,depth-1,key,next);if(rc)return rc;end=next;
        }else{
            unsigned len=le16(e+4);if(!len||len>32768||le16(e+6)||(uint64_t)key+len>upper)return -22;
            int rc=ex_walk_add(w,key,le32(e+8),len);if(rc)return rc;end=(uint64_t)key+len;
        }
    }return 0;
}
static inline int ex_walk_tree(struct ex_fs *f,const unsigned char *root,uint64_t size,unsigned char *scratch,ex_tree_visit visit,void *ctx,unsigned *allocated){
    unsigned depth=le16(root+6);if(f->bs!=4096||depth>EX_TREE_DEPTH||size>ex_size_limit(f))return -95;
    struct ex_walk w={f,scratch,visit,ctx,0};
    int rc=ex_walk_node(&w,root,0,depth,0,(size+4095)/4096);if(rc)return rc;
    *allocated=(unsigned)w.total;return 0;
}
struct ex_walk_adapter {ex_extent_visit visit;void *ctx;};
static inline int ex_walk_adapt(void *ctx,uint64_t logical,uint32_t block,unsigned len){
    struct ex_walk_adapter *a=ctx;(void)logical;return a->visit(a->ctx,block,len);
}
static inline int ex_walk_written(struct ex_fs *f,const unsigned char *root,uint64_t size,unsigned char *scratch,ex_extent_visit visit,void *ctx,unsigned *allocated){
    struct ex_walk_adapter a={visit,ctx};return ex_walk_tree(f,root,size,scratch,ex_walk_adapt,&a,allocated);
}
#endif
