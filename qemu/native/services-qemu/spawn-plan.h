/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_SPAWN_PLAN_H
#define VM_SPAWN_PLAN_H
#include "posix-fd.h"
#include "abi/spawn_calls.h"
/* A serialized launch owns a reference to every selected open description.
 * Capture first, publish child only after ELF validation. The caller must
 * release all holds on every failed launch. No temporary child FD aliases. */
struct vm_spawn_plan {
    unsigned count,flags;
    unsigned destination[VM_FD_MAX];
    struct pf_hold held[VM_FD_MAX];
};
static inline void spawn_plan_drop(struct vm_spawn_plan *plan,struct pf_state *ps,struct sv_state *sv){
    while(plan->count)pf_hold_drop(ps,sv,&plan->held[--plan->count]);
    plan->flags=0;
}
static inline int spawn_plan_capture(struct vm_spawn_plan *plan,struct pf_state *ps,struct sv_state *sv,struct vf_table *src,unsigned proc,const struct vm_spawn_fds *req){
    if(plan->count)return -16;
    if(req->count>VM_FD_MAX||req->flags&~VM_SPAWN_FLAGS)return -22;
    unsigned seen[VM_FD_MAX]={0};
    for(unsigned i=0;i<req->count;i++){
        int f=req->map[i].source,g=req->map[i].destination;
        if(f<0||f>=(int)VM_FD_MAX||!src->fd[f].node)return -9;
        if(g<0||g>=(int)VM_FD_MAX||seen[g])return -22;
        seen[g]=1;
    }
    plan->flags=req->flags;
    for(unsigned i=0;i<req->count;i++){
        unsigned f=(unsigned)req->map[i].source;
        int rc=pf_hold_fd(ps,sv,src,proc,f,&plan->held[i]);
        if(rc){spawn_plan_drop(plan,ps,sv);return rc;}
        plan->destination[i]=(unsigned)req->map[i].destination;
        plan->count++;
    }
    return 0;
}
static inline void spawn_plan_install(struct vm_spawn_plan *plan,struct pf_state *ps,struct vf_table *dst,unsigned proc){
    for(unsigned i=0;i<plan->count;i++)pf_install(ps,dst,proc,plan->destination[i],&plan->held[i],0);
    plan->count=0;plan->flags=0;
}
#endif
