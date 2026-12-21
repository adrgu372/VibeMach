/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_MEMORY_FILE_H
#define VM_MEMORY_FILE_H
#include "vm_pages.h"
/* Bounded anonymous files. Frames stay alive independently of descriptors
 * while mapped. Size is immutable after the first successful nonzero resize,
 * so existing mappings never silently address recycled physical frames. */
#define SM_FILES 32u
#define SM_PAGES 8192u
struct sm_file { unsigned refs, pages; uint64_t size; uint32_t frame[SM_PAGES]; };
static inline int sm_ref(struct sm_file *m){
    if(!m->refs)return -9;
    if(m->refs==UINT32_MAX)return -23;
    m->refs++;return 0;
}
static inline void sm_drop(struct sm_file *m,struct vp_pool *p){
    if(!m->refs||--m->refs)return;
    for(unsigned j=0;j<m->pages;j++){(void)vp_put(p,m->frame[j]);m->frame[j]=0;}
    m->size=0;m->pages=0;
}
static inline int sm_resize(struct sm_file *m,struct vp_pool *p,uint64_t size){
    if(!m->refs)return -9;
    if(size==m->size)return 0;
    if(m->size)return -95;
    if(size>(uint64_t)SM_PAGES*VP_SIZE)return -27;
    unsigned n=(unsigned)((size+VP_SIZE-1)/VP_SIZE);
    if(!p||n>vp_free_count(p))return -12;
    unsigned j=0;
    for(;j<n;j++){
        unsigned f=vp_alloc(p);
        if(!f)break;
        m->frame[j]=f;
        uint8_t *b=vp_address(p,f);
        for(unsigned k=0;k<VP_SIZE;k++)b[k]=0;
    }
    if(j!=n){while(j){j--;vp_put(p,m->frame[j]);m->frame[j]=0;}return -12;}
    m->size=size;m->pages=n;return 0;
}
static inline int sm_io(struct sm_file *m,struct vp_pool *p,uint64_t pos,uint8_t *buf,unsigned n,int write){
    if(!m->refs)return -9;
    if(!n)return 0;
    if(pos>=m->size)return write?-27:0;
    if(n>m->size-pos)n=(unsigned)(m->size-pos);
    unsigned done=0;
    while(done<n){
        unsigned j=(unsigned)(pos/VP_SIZE),off=(unsigned)(pos%VP_SIZE),k=VP_SIZE-off;
        if(k>n-done)k=n-done;
        uint8_t *mem=vp_address(p,m->frame[j]);
        if(!mem)return -5;
        for(unsigned a=0;a<k;a++)if(write)mem[off+a]=buf[done+a];else buf[done+a]=mem[off+a];
        pos+=k;done+=k;
    }
    return (int)done;
}
#endif
