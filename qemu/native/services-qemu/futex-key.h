/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_FUTEX_KEY_H
#define VM_FUTEX_KEY_H
#include "futex.h"
#include "vm_pages.h"
/* Private keys are address-space/VA. Non-private futexes on explicitly
 * MAP_SHARED memfd frames use the frame index + offset and a separate
 * key namespace. Pin held frames until wake, timeout, interruption or exit. */
struct vm_futex_key {unsigned process,frame;uint64_t address;};
static inline int futex_key(unsigned proc,uint64_t address,unsigned shared,const struct vp_slot *slot,struct vm_futex_key *key){
    *key=(struct vm_futex_key){.process=proc,.address=address};
    if(!shared||!slot)return 0;
    if(slot->shared){
        if(!slot->frame)return -14;
        *key=(struct vm_futex_key){.process=VM_PROCS,.frame=slot->frame,
            .address=(uint64_t)slot->frame*VP_SIZE+(address&(VP_SIZE-1))};
    }else if(slot->max_perm)return -95; /* legacy Mach shares not tracked */
    return 0;
}
static inline int futex_wait_pin(struct vm_futex_queue *q,struct vp_pool *p,unsigned pins[VM_THREADS],unsigned thread,struct vm_futex_key key){
    if(thread>=VM_THREADS||pins[thread])return -22;
    if(key.frame&&vp_ref(p,key.frame))return -23;
    int r=futex_add(q,thread,key.process,key.address);
    if(r){if(key.frame)vp_put(p,key.frame);return r;}
    pins[thread]=key.frame;return 0;
}
static inline int futex_wait_remove(struct vm_futex_queue *q,struct vp_pool *p,unsigned pins[VM_THREADS],unsigned thread){
    futex_remove(q,thread);unsigned frame=pins[thread];pins[thread]=0;
    return frame?vp_put(p,frame):0;
}
#endif
