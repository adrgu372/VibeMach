#ifndef VM_PAGES_H
#define VM_PAGES_H
#include <stdint.h>
#include "physmem.h"
#include "abi/vm_calls.h"

#define VP_SIZE PM_PAGE_SIZE
#define VP_LEGACY_SLOTS VM_ANON_PAGES
#define VP_NORMAL_SLOTS (VP_LEGACY_SLOTS+VM_ANON_EXT_PAGES)
#define VP_SLOTS (VP_NORMAL_SLOTS+VM_GC_PAGES)
#define VP_BASE VM_ANON_BASE
#define VP_R VM_PROT_READ
#define VP_W VM_PROT_WRITE
_Static_assert(VP_SIZE == VM_ANON_PAGE_BYTES, "anonymous page ABI");
#define VP_RESERVED UINT16_MAX

struct vp_pool {
    uint16_t *refs;
    uint64_t base;
    unsigned count, reserved, used, peak, allocs, hint;
};

struct vp_slot {
    uint32_t frame;
    unsigned char perm, cow, max_perm, shared;
}; /* frame 0 = not resident */

/* Caller serializes these operations and the corresponding page tables. */
static inline void vp_init(struct vp_pool *p, uint16_t *refs, unsigned count, uint64_t base) {
    *p = (struct vp_pool){ .refs = refs, .base = base, .count = count };
    for (unsigned i = 0; i < count; i++) p->refs[i] = 0;
}

static inline int vp_reserve(struct vp_pool *p, unsigned first, unsigned count) {
    if (p->used || first > p->count || count > p->count - first) return -22;
    for (unsigned i = first; i < first + count; i++) {
        if (p->refs[i] == VP_RESERVED) continue;
        p->refs[i] = VP_RESERVED;
        p->reserved++;
    }
    return 0;
}

static inline unsigned vp_free_count(const struct vp_pool *p) {
    return p->count - p->reserved - p->used;
}

static inline unsigned vp_alloc(struct vp_pool *p) {
    if (!vp_free_count(p)) return 0;
    for (unsigned i = p->hint; i < p->count; i++) {
        if (p->refs[i]) continue;
        p->refs[i] = 1;
        p->hint = i + 1;
        p->allocs++;
        if (++p->used > p->peak) p->peak = p->used;
        return i + 1;
    }
    return 0;
}

static inline int vp_ref(struct vp_pool *p, unsigned frame) {
    if (!frame || frame > p->count || !p->refs[frame - 1] ||
        p->refs[frame - 1] >= VP_RESERVED - 1) return -1;
    p->refs[frame - 1]++;
    return 0;
}

static inline int vp_put(struct vp_pool *p, unsigned frame) {
    if (!frame || frame > p->count || !p->refs[frame - 1] ||
        p->refs[frame - 1] == VP_RESERVED) return -1;
    if (!--p->refs[frame - 1]) {
        p->used--;
        if (frame - 1 < p->hint) p->hint = frame - 1;
    }
    return 0;
}

static inline void *vp_address(const struct vp_pool *p, unsigned frame) {
    if (!frame || frame > p->count || !p->refs[frame - 1] ||
        p->refs[frame - 1] == VP_RESERVED) return 0;
    return (void *)(uintptr_t)(p->base + (uint64_t)(frame - 1) * VP_SIZE);
}
static inline uint64_t vp_va(unsigned slot){
    if(slot>=VP_NORMAL_SLOTS)return VM_GC_BASE+(uint64_t)(slot-VP_NORMAL_SLOTS)*VP_SIZE;
    return slot<VP_LEGACY_SLOTS?VP_BASE+(uint64_t)slot*VP_SIZE:VM_ANON_EXT_BASE+(uint64_t)(slot-VP_LEGACY_SLOTS)*VP_SIZE;
}
static inline int vp_range(uint64_t a,uint64_t len,unsigned *first,unsigned *count){
    if(!len||a%VP_SIZE||len%VP_SIZE)return -22;
    uint64_t base,bytes;unsigned start;
    if(a>=VP_BASE&&a-VP_BASE<(uint64_t)VP_LEGACY_SLOTS*VP_SIZE){base=VP_BASE;bytes=(uint64_t)VP_LEGACY_SLOTS*VP_SIZE;start=0;}
    else if(a>=VM_ANON_EXT_BASE&&a-VM_ANON_EXT_BASE<(uint64_t)VM_ANON_EXT_PAGES*VP_SIZE){base=VM_ANON_EXT_BASE;bytes=(uint64_t)VM_ANON_EXT_PAGES*VP_SIZE;start=VP_LEGACY_SLOTS;}
#if VM_GC_PAGES
    else if(a>=VM_GC_BASE&&a<VM_GC_END){base=VM_GC_BASE;bytes=VM_GC_END-base;start=VP_NORMAL_SLOTS;}
#endif
    else return -22;
    if(len>bytes-(a-base))return -22;
    *first=start+(unsigned)((a-base)/VP_SIZE);*count=(unsigned)(len/VP_SIZE);return 0;
}
/* First fit never crosses the hole between virtual windows. */
static inline int vp_find_run(const struct vp_slot *slots,unsigned need,unsigned extended_first,unsigned *first){
    if(!need||need>VM_ANON_EXT_PAGES)return -22;
    for(unsigned pass=0;pass<2;pass++){
        unsigned ext=!!extended_first ^ pass;
        unsigned begin=ext?VP_LEGACY_SLOTS:0,end=ext?VP_NORMAL_SLOTS:VP_LEGACY_SLOTS,run=0;
        for(unsigned j=begin;j<end;j++){run=slots[j].perm?0:run+1;if(run==need){*first=j+1-need;return 0;}}
    }return -12;
}
static inline int vp_perm(uint64_t p){return p==VP_R||p==(VP_R|VP_W);}
static inline int vp_map_perm(uint64_t p){return p==VM_PROT_NONE||vp_perm(p);}
#endif
