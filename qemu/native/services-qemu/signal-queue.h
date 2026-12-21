/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_SIGNAL_QUEUE_H
#define VM_SIGNAL_QUEUE_H
#include "abi/unix_calls.h"
#define VX_BIT(n) (UINT64_C(1)<<((n)-1))
#define VX_Q 64u
/* Scheduler lock protects each queue. Standard signals coalesce; real-time
 * signals remain FIFO within the same number. Reserve room for standard signals. */
struct vx_pending {uint64_t bits;unsigned count;struct vx_info queue[VX_Q];};
static inline int vx_push(struct vx_pending *q,unsigned n,unsigned sender,int code,uint64_t val){
    if(!n||n>64)return -22;
    if(n<32&&(q->bits&VX_BIT(n)))return 0;
    if(q->count==VX_Q||(n>=32&&q->count>=VX_Q-31))return -11;
    q->queue[q->count++]=(struct vx_info){.signo=(int)n,.pid=sender,.uid=sender?1000:0,.code=code,.value=val};
    q->bits|=VX_BIT(n);return 0;
}
static inline int vx_take(struct vx_pending *q,uint64_t mask,struct vx_info *info){
    uint64_t bits=mask&q->bits;if(!bits)return 0;
    unsigned n=(unsigned)__builtin_ctzll(bits)+1,found=0;
    for(unsigned j=0;j<q->count;j++)if(q->queue[j].signo==(int)n){*info=q->queue[j];found=j+1;break;}
    if(!found)return 0;
    for(unsigned k=found;k<q->count;k++)q->queue[k-1]=q->queue[k];
    q->count--;q->bits&=~VX_BIT(n);
    for(unsigned k=0;k<q->count;k++)if(q->queue[k].signo==(int)n)q->bits|=VX_BIT(n);
    return (int)n;
}
static inline void vx_clear(struct vx_pending *q,uint64_t mask){struct vx_info info;while(vx_take(q,mask,&info)){}}
static inline int vx_take_combined(struct vx_pending *local,struct vx_pending *process,uint64_t mask,struct vx_info *info){
    uint64_t bits=(local->bits|process->bits)&mask;
    if(!bits)return 0;
    uint64_t bit=bits&(~bits+1);
    return vx_take(local->bits&bit?local:process,bit,info);
}
#endif
