#ifndef VM_PI_NET_H
#define VM_PI_NET_H
/* Shared stack -> bounded Ethernet queue. All functions called under the
 * scheduler lock; CPU0 copies one frame and performs SDIO outside the lock. */
#include "net.h"
#define PI_NET_QUEUE 8u
struct pi_net_queue { unsigned head,count; struct {unsigned size;uint8_t data[VN_FRAME];} frame[PI_NET_QUEUE]; };
static inline int pi_net_enqueue(void *ctx,const uint8_t *frame,unsigned size){
    struct pi_net_queue *q=ctx;
    if(!size||size>VN_FRAME)return -22;
    if(q->count==PI_NET_QUEUE)return -11;
    unsigned i=(q->head+q->count)%PI_NET_QUEUE;
    q->frame[i].size=size;vn_copy(q->frame[i].data,frame,size);q->count++;return 0;
}
static inline unsigned pi_net_peek(struct pi_net_queue *q,uint8_t out[VN_FRAME]){
    if(!q->count)return 0;
    unsigned n=q->frame[q->head].size;vn_copy(out,q->frame[q->head].data,n);return n;
}
static inline void pi_net_pop(struct pi_net_queue *q){if(q->count){q->head=(q->head+1)%PI_NET_QUEUE;q->count--;}}
/* Keep generation counters across disconnect/reconnect; previously issued
 * UDP/TCP/listener handles must never be revived by a new association. */
static inline void pi_net_link(struct vn_net *n,struct pi_net_queue *q,const uint8_t *mac){
    uint32_t udp[VN_SOCKETS],tcp[VN_TCP_SOCKETS],listen[VN_TCP_LISTENERS];
    for(unsigned i=0;i<VN_SOCKETS;i++)udp[i]=n->sockets[i].generation;
    for(unsigned i=0;i<VN_TCP_SOCKETS;i++)tcp[i]=n->tcp[i].generation;
    for(unsigned i=0;i<VN_TCP_LISTENERS;i++)listen[i]=n->listeners[i].generation;
    const uint8_t zero[6]={0};
    vn_init(n,mac?mac:zero,0,0,0,mac?pi_net_enqueue:0,q);
    for(unsigned i=0;i<VN_SOCKETS;i++)n->sockets[i].generation=udp[i];
    for(unsigned i=0;i<VN_TCP_SOCKETS;i++)n->tcp[i].generation=tcp[i];
    for(unsigned i=0;i<VN_TCP_LISTENERS;i++)n->listeners[i].generation=listen[i];
    q->head=q->count=0;
}
#endif
