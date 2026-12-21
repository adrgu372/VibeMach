#ifndef VM_LIFECYCLE_H
#define VM_LIFECYCLE_H
#include <stdint.h>
/* All callers hold scheduler lock. A handle encodes generation and slot+1.
 * Do not wrap: retired slots can never revive stale handles. */
struct life_slot { uint32_t generation; unsigned owner,kind,orphan,die_with_parent; uint64_t waiting,exception_port; };
static inline uint64_t life_handle(const struct life_slot *l,unsigned i){return ((uint64_t)l->generation<<32)|(i+1u);}
static inline int life_decode(const struct life_slot *l,unsigned first,unsigned count,uint64_t h,unsigned owner,unsigned kind){
    uint32_t n=(uint32_t)h; if(!n||n-1<first||n-1>=count)return -1;
    unsigned i=n-1; if(!l[i].kind||l[i].kind!=kind||l[i].owner!=owner||life_handle(&l[i],i)!=h)return -1;
    return (int)i;
}
static inline int life_open(struct life_slot *l,unsigned owner,unsigned kind){
    if(l->kind||l->generation==UINT32_MAX)return -1;
    l->generation++;l->owner=owner;l->kind=kind;l->orphan=0;l->die_with_parent=0;l->waiting=0;l->exception_port=0;return 0;
}
static inline void life_close(struct life_slot *l){l->kind=0;l->owner=0;l->orphan=0;l->die_with_parent=0;l->waiting=0;l->exception_port=0;}
#endif
