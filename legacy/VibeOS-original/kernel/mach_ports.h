#ifndef VIBE_MACH_PORTS_H
#define VIBE_MACH_PORTS_H
#include <stdint.h>
#include <stddef.h>
#define MK_PORTS 16u
#define MK_QUEUE 8u
#define MK_MSG 64u
/* Internal bounded queue. Caller serializes access. No hardware protection. */
typedef struct { uint32_t sender, len; unsigned char data[MK_MSG]; } mk_message;
typedef struct { uint32_t id, owner, head, count; mk_message queue[MK_QUEUE]; } mk_port;
typedef struct { uint32_t next; mk_port ports[MK_PORTS]; } mk_table;
static inline mk_port *mk_find(mk_table *t,uint32_t id) {
    if (!id) return 0;
    for (unsigned i=0;i<MK_PORTS;i++) if(t->ports[i].id==id) return &t->ports[i];
    return 0;
}
static inline uint32_t mk_create(mk_table *t,uint32_t owner) {
    if(!owner || t->next==UINT32_MAX) return 0;
    for(unsigned i=0;i<MK_PORTS;i++) if(!t->ports[i].id) {
        mk_port *p=&t->ports[i]; p->owner=owner; p->head=p->count=0; p->id=++t->next; return p->id;
    }
    return 0;
}
/* 0 success, -1 bad argument/port/owner, -2 queue full/empty, -3 short buffer */
static inline int mk_send(mk_table *t,uint32_t sender,uint32_t id,const void *data,unsigned len) {
    mk_port *p=mk_find(t,id); if(!p||!sender||!data||!len||len>MK_MSG) return -1;
    if(p->count==MK_QUEUE) return -2;
    mk_message *m=&p->queue[(p->head+p->count)%MK_QUEUE];
    m->sender=sender; m->len=len;
    for(unsigned i=0;i<len;i++) m->data[i]=((const unsigned char*)data)[i];
    p->count++; return 0;
}
static inline int mk_recv(mk_table *t,uint32_t owner,uint32_t id,void *data,unsigned cap,uint32_t *sender) {
    mk_port *p=mk_find(t,id); if(!p||!owner||p->owner!=owner||!data) return -1;
    if(!p->count) return -2;
    mk_message *m=&p->queue[p->head]; if(cap<m->len) return -3;
    for(unsigned i=0;i<m->len;i++) ((unsigned char*)data)[i]=m->data[i];
    if(sender) *sender=m->sender;
    int n=(int)m->len; p->head=(p->head+1)%MK_QUEUE; p->count--; return n;
}
static inline int mk_close(mk_table *t,uint32_t owner,uint32_t id) {
    mk_port *p=mk_find(t,id); if(!p||!owner||p->owner!=owner) return -1;
    p->id=p->owner=p->head=p->count=0; return 0;
}
static inline void mk_reap(mk_table *t,uint32_t owner) {
    if(!owner) return;
    for(unsigned i=0;i<MK_PORTS;i++) if(t->ports[i].owner==owner) t->ports[i].id=t->ports[i].owner=t->ports[i].head=t->ports[i].count=0;
}
#endif
