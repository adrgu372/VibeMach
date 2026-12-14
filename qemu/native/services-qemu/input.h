#ifndef VIBE_INPUT_H
#define VIBE_INPUT_H
#include "abi/display_calls.h"
#define VI_RING 128u
struct vi_events {struct vm_input_event data[VI_RING];unsigned head,count,dropped;};
static inline int vi_put(struct vi_events *q,struct vm_input_event e){if(e.type>VM_EV_ABS)return -22;if(q->count==VI_RING){q->dropped++;return -28;}q->data[(q->head+q->count)%VI_RING]=e;q->count++;return 0;}
static inline int vi_get(struct vi_events *q,struct vm_input_event *e){if(!q->count)return -11;*e=q->data[q->head];q->head=(q->head+1)%VI_RING;q->count--;return 0;}
#endif
