/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_NOTIFY_FD_H
#define VM_NOTIFY_FD_H
#include <stdint.h>
#include "abi/event_calls.h"
#include "abi/posix_calls.h"
#define ND_FILES 64u
#define ND_MAX_COUNT (UINT64_MAX-1)
#define ND_NS UINT64_C(1000000000)
enum {ND_EVENT=1,ND_TIMER=2};
struct nd_object {uint64_t count,next,interval;unsigned refs,kind,semaphore,armed;};
static inline int nd_ref(struct nd_object *o){
    if(!o->refs)return -9;if(o->refs==UINT32_MAX)return -23;o->refs++;return 0;
}
static inline void nd_drop(struct nd_object *o){if(o->refs&&!--o->refs)*o=(struct nd_object){0};}
static inline int nd_time(uint64_t sec,uint64_t ns,uint64_t *out){
    if(ns>=ND_NS||sec>(UINT64_MAX-ns)/ND_NS)return -22;*out=sec*ND_NS+ns;return 0;
}
static inline void nd_update(struct nd_object *o,uint64_t now){
    if(o->kind!=ND_TIMER||!o->armed||now<o->next)return;
    uint64_t count=1;
    if(o->interval){
        uint64_t extra=(now-o->next)/o->interval;count=extra==UINT64_MAX?UINT64_MAX:extra+1;
        if(count>(UINT64_MAX-o->next)/o->interval)o->armed=0;
        else o->next+=count*o->interval;
    }else o->armed=0;
    o->count=count>UINT64_MAX-o->count?UINT64_MAX:o->count+count;
}
static inline void nd_get(struct nd_object *o,uint64_t now,struct vm_timer_spec *out){
    nd_update(o,now);
    uint64_t left=o->armed&&o->next>now?o->next-now:0;
    *out=(struct vm_timer_spec){o->interval/ND_NS,o->interval%ND_NS,left/ND_NS,left%ND_NS};
}
static inline int nd_set(struct nd_object *o,uint64_t now,unsigned flags,const struct vm_timer_spec *in,struct vm_timer_spec *old){
    if(!o->refs||o->kind!=ND_TIMER)return -22;
    uint64_t value,interval;
    if(flags&~VM_TIMER_ABSTIME||nd_time(in->interval_sec,in->interval_ns,&interval)||nd_time(in->value_sec,in->value_ns,&value))return -22;
    if(value&&!(flags&VM_TIMER_ABSTIME)&&value>UINT64_MAX-now)return -22;
    if(old)nd_get(o,now,old);
    o->count=0;o->armed=!!value;o->interval=interval;o->next=value?((flags&VM_TIMER_ABSTIME)?value:now+value):0;
    return 0;
}
static inline int nd_read(struct nd_object *o,uint64_t now,uint64_t *out){
    if(!o->refs)return -9;
    nd_update(o,now);if(!o->count)return -11;
    *out=o->semaphore?1:o->count;o->count-=*out;return 8;
}
static inline int nd_write(struct nd_object *o,uint64_t value){
    if(!o->refs)return -9;if(o->kind!=ND_EVENT||value==UINT64_MAX)return -22;
    if(value>ND_MAX_COUNT-o->count)return -11;o->count+=value;return 8;
}
static inline unsigned nd_poll(struct nd_object *o,uint64_t now){
    if(!o->refs)return VM_POLLNVAL;
    nd_update(o,now);
    return (o->count?VM_POLLIN:0)|(o->kind==ND_EVENT&&o->count<ND_MAX_COUNT?VM_POLLOUT:0);
}
#endif
