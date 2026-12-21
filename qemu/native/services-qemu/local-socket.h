/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_LOCAL_SOCKET_H
#define VM_LOCAL_SOCKET_H
#include <stdint.h>
#include "abi/posix_calls.h"
#include "abi/socket_calls.h"
#include "abi/local_calls.h"
#define SL_PAIRS 32u
#define SL_BACKLOG 8u
enum {SL_CONNECTED=0,SL_NEW,SL_BOUND,SL_LISTEN};
#define SL_CAP 8192u
struct sl_ring { unsigned head,count; uint64_t read_seq,write_seq; uint8_t bytes[SL_CAP]; };
struct sl_pair {
    struct sl_ring input[2];
    unsigned refs[2];
    uint8_t read_closed[2], write_closed[2];
    unsigned mode,bound,head,pending,backlog;
    unsigned queue[SL_BACKLOG];
    struct vm_local_addr address[2];
    struct vm_peercred identity[2];
};
/* All operations are under the scheduler lock. A descriptor reference
 * is one reference to an endpoint; shutdown is shared by dup/fork. */
static inline void sl_init(struct sl_pair *p) {
    p->mode=SL_CONNECTED;p->bound=p->head=p->pending=p->backlog=0;
    p->address[0]=(struct vm_local_addr){0};p->address[1]=(struct vm_local_addr){0};
    p->identity[0]=p->identity[1]=(struct vm_peercred){0};
    for(unsigned side=0;side<2;side++){
        p->input[side].head=p->input[side].count=0;
        p->input[side].read_seq=p->input[side].write_seq=0;
        p->read_closed[side]=p->write_closed[side]=0;
        p->refs[side]=1;
    }
}
static inline int sl_live(const struct sl_pair *p,unsigned side) {
    return side<2&&p->refs[side]!=0;
}
static inline int sl_ref(struct sl_pair *p,unsigned side) {
    if(!sl_live(p,side))return -9;
    if(p->refs[side]==UINT32_MAX)return -23;
    p->refs[side]++;return 0;
}
static inline int sl_shutdown(struct sl_pair *p,unsigned side,unsigned how) {
    if(!sl_live(p,side))return -9;
    if(how>VM_SHUT_RDWR)return -22;
    if(p->mode!=SL_CONNECTED)return -107;
    if(how==VM_SHUT_RD||how==VM_SHUT_RDWR){
        p->read_closed[side]=1;
        p->input[side].head=p->input[side].count=0;
        p->input[side].read_seq=p->input[side].write_seq;
    }
    if(how==VM_SHUT_WR||how==VM_SHUT_RDWR)p->write_closed[side]=1;
    return 0;
}
static inline void sl_drop(struct sl_pair *p,unsigned side) {
    if(!sl_live(p,side))return;
    if(p->refs[side]==1){
        if(p->mode==SL_CONNECTED)(void)sl_shutdown(p,side,VM_SHUT_RDWR);
        if(!side)p->bound=0;
    }
    p->refs[side]--;
}
static inline int sl_read(struct sl_pair *p,unsigned side,uint8_t *out,unsigned n,unsigned peek) {
    if(!sl_live(p,side))return -9;
    if(p->mode!=SL_CONNECTED)return -107;
    if(!n||p->read_closed[side])return 0;
    struct sl_ring *r=&p->input[side];
    if(!r->count)return p->write_closed[side^1]||!p->refs[side^1]?0:-11;
    if(n>r->count)n=r->count;
    for(unsigned j=0;j<n;j++)out[j]=r->bytes[(r->head+j)%SL_CAP];
    if(!peek){r->head=(r->head+n)%SL_CAP;r->count-=n;r->read_seq+=n;}
    return (int)n;
}
static inline int sl_write(struct sl_pair *p,unsigned side,const uint8_t *in,unsigned n) {
    if(!sl_live(p,side))return -9;
    if(p->mode!=SL_CONNECTED)return -107;
    if(p->write_closed[side]||!p->refs[side^1]||p->read_closed[side^1])return -32;
    if(!n)return 0;
    struct sl_ring *r=&p->input[side^1];
    if(! (SL_CAP-r->count))return -11;
    if(n>SL_CAP-r->count)n=SL_CAP-r->count;
    for(unsigned j=0;j<n;j++)r->bytes[(r->head+r->count+j)%SL_CAP]=in[j];
    r->count+=n;r->write_seq+=n;return (int)n;
}
static inline unsigned sl_poll(const struct sl_pair *p,unsigned side) {
    if(!sl_live(p,side))return VM_POLLNVAL;
    if(p->mode==SL_LISTEN)return p->pending?VM_POLLIN:0;
    if(p->mode!=SL_CONNECTED)return VM_POLLHUP|VM_POLLOUT;
    unsigned peer=side^1,ev=0;
    if(p->input[side].count||p->read_closed[side]||p->write_closed[peer]||!p->refs[peer])ev|=VM_POLLIN;
    if(p->write_closed[peer]||!p->refs[peer])ev|=VM_POLLRDHUP;
    /* Writes which immediately fail are ready too: never make an event
       loop block forever waiting on a closed peer. */
    if(p->write_closed[side]||p->read_closed[peer]||!p->refs[peer]||p->input[peer].count<SL_CAP)ev|=VM_POLLOUT;
    if(!p->refs[peer]||(p->write_closed[side]&&p->write_closed[peer]))ev|=VM_POLLHUP;
    return ev;
}
/* Abstract Unix namespace: exact byte strings (including embedded NUL),
 * released by last bound-endpoint close. Filesystem socket nodes are
 * intentionally not simulated by registry entries. */
static inline int sl_addr_ok(const struct vm_local_addr *a){
    if(a->reserved||a->length>VM_LOCAL_NAME_MAX||a->length<2)return -22;
    return a->name[0]?-95:0;
}
static inline int sl_addr_equal(const struct vm_local_addr *a,const struct vm_local_addr *b){
    if(a->length!=b->length)return 0;
    for(unsigned j=0;j<a->length;j++)if(a->name[j]!=b->name[j])return 0;
    return 1;
}
static inline int sl_find(const struct sl_pair *pairs,const struct vm_local_addr *a){
    for(unsigned j=0;j<SL_PAIRS;j++)if(pairs[j].refs[0]&&pairs[j].bound&&sl_addr_equal(&pairs[j].address[0],a))return (int)j;
    return -1;
}
static inline int sl_bind(struct sl_pair *pairs,unsigned id,const struct vm_local_addr *a){
    struct sl_pair *p=&pairs[id];int rc=sl_addr_ok(a);if(rc)return rc;
    if(p->mode!=SL_NEW||p->bound)return -22;
    if(sl_find(pairs,a)>=0)return -98;
    p->address[0]=*a;p->bound=1;p->mode=SL_BOUND;return 0;
}
static inline int sl_listen(struct sl_pair *p,unsigned backlog){
    if(p->mode!=SL_BOUND&&p->mode!=SL_LISTEN)return -22;
    p->mode=SL_LISTEN;p->backlog=backlog>SL_BACKLOG?SL_BACKLOG:backlog?backlog:1;return 0;
}
static inline int sl_connect_cred(struct sl_pair *pairs,unsigned id,const struct vm_local_addr *a,struct vm_peercred cred){
    struct sl_pair *p=&pairs[id];int rc=sl_addr_ok(a);if(rc)return rc;
    if(p->mode==SL_CONNECTED)return -106;
    if(p->mode!=SL_NEW&&p->mode!=SL_BOUND)return -22;
    int dest=sl_find(pairs,a);if(dest<0)return -111;
    struct sl_pair *server=&pairs[dest];if(server->mode!=SL_LISTEN)return -111;
    if(server->pending>=server->backlog)return -11;
    p->mode=SL_CONNECTED;p->refs[1]=1;p->address[1]=server->address[0];
    p->identity[0]=cred;p->identity[1]=server->identity[0];
    server->queue[(server->head+server->pending)%SL_BACKLOG]=id;server->pending++;
    return 0;
}
static inline int sl_connect(struct sl_pair *pairs,unsigned id,const struct vm_local_addr *a){
    return sl_connect_cred(pairs,id,a,(struct vm_peercred){0});
}
static inline int sl_peercred(const struct sl_pair *p,unsigned side,struct vm_peercred *out){
    if(!sl_live(p,side))return -9;
    if(p->mode!=SL_CONNECTED)return -107;
    *out=p->identity[side^1];return 0;
}
static inline int sl_take(struct sl_pair *server){
    if(server->mode!=SL_LISTEN)return -22;
    if(!server->pending)return -11;
    unsigned id=server->queue[server->head];
    server->head=(server->head+1)%SL_BACKLOG;server->pending--;return (int)id;
}
#endif
