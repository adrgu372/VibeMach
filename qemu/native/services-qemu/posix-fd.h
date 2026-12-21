#ifndef VM_POSIX_FD_H
#define VM_POSIX_FD_H
#include "services.h"
#include "abi/posix_calls.h"
#define PF_ANC_SLOTS 8u
#define PF_COUNT (SV_TASKS*VF_FDS+SL_PAIRS*2u*PF_ANC_SLOTS*VM_SCM_FDS)
struct pf_ofd { uint64_t pos; unsigned flags, nonblock, refs; };
struct pf_slot { uint16_t index; uint8_t cloexec; };
struct pf_hold {struct vf_fd fd; uint16_t index;};
struct pf_anc {uint64_t at;unsigned count;struct pf_hold held[VM_SCM_FDS];};
struct pf_anc_queue {unsigned head,count;struct pf_anc record[PF_ANC_SLOTS];};
struct pf_state {
    struct pf_slot slots[SV_TASKS][VF_FDS];
    struct pf_ofd ofd[PF_COUNT];
    struct pf_anc_queue anc[SL_PAIRS][2];
};
_Static_assert(PF_COUNT<65535,"descriptor index range");
_Static_assert(SL_PAIRS<=32,"ancillary cycle detection bitset");
/* Only called with the scheduler lock, and serialized against disk I/O. */
static inline struct pf_ofd *pf_get(struct pf_state *s,struct vf_table *t,unsigned p,unsigned f){
    if(f>=VF_FDS||!t->fd[f].node)return 0;
    struct pf_slot *slot=&s->slots[p][f];
    if(!slot->index){
        unsigned n=0;while(n<PF_COUNT&&s->ofd[n].refs)n++;
        if(n==PF_COUNT)return 0; /* number of descriptions cannot exceed open descriptors */
        s->ofd[n]=(struct pf_ofd){.pos=t->fd[f].pos,.flags=t->fd[f].flags,.refs=1};
        slot->index=(uint16_t)(n+1);
    }
    return &s->ofd[slot->index-1];
}
static inline void pf_unref(struct pf_state *s,unsigned index){
    if(index){struct pf_ofd *o=&s->ofd[index-1];if(!--o->refs)*o=(struct pf_ofd){0};}
}
static inline void pf_forget(struct pf_state *s,unsigned p,unsigned f){
    struct pf_slot *slot=&s->slots[p][f];
    pf_unref(s,slot->index);
    *slot=(struct pf_slot){0};
}
static inline void pf_release(struct pf_state *,struct sv_state *,struct vf_fd *);
static inline void pf_anc_pop(struct pf_state *s,struct sv_state *sv,struct pf_anc_queue *q){
    struct pf_anc *a=&q->record[q->head];
    q->head=(q->head+1)%PF_ANC_SLOTS;q->count--;
    unsigned n=a->count;a->count=0;
    for(unsigned j=0;j<n;j++){
        struct pf_hold h=a->held[j];a->held[j]=(struct pf_hold){0};
        if(h.index){pf_unref(s,h.index);pf_release(s,sv,&h.fd);}
    }
}
static inline void pf_anc_clear(struct pf_state *s,struct sv_state *sv,unsigned node){
    if(!sv_issocket(node))return;
    struct pf_anc_queue *q=&s->anc[(node-SV_SOCKET_BASE)/2][sv_socket_side(node)];
    while(q->count)pf_anc_pop(s,sv,q);
}
static inline void pf_release(struct pf_state *s,struct sv_state *sv,struct vf_fd *d){
    unsigned node=d->node;
    struct sl_pair *sock=sv_socket_get(sv,node);
    unsigned last=sock&&sock->refs[sv_socket_side(node)]==1;
    if(last&&!sv_socket_side(node)&&sock->mode==SL_LISTEN)while(sock->pending){
        int id=sl_take(sock);if(id<0)break;
        struct vf_fd pending={SV_SOCKET_BASE+2*(unsigned)id+1,VF_READ|VF_WRITE,0};
        pf_release(s,sv,&pending);
    }
    sv_drop(sv,d);
    if(last)pf_anc_clear(s,sv,node);
}
static inline void pf_close(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned p,unsigned f){
    pf_forget(s,p,f);pf_release(s,sv,&t->fd[f]);
}
static inline void pf_close_all(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned p){
    for(unsigned f=0;f<VF_FDS;f++)pf_close(s,sv,t,p,f);
}
static inline void pf_exec(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned p){
    for(unsigned f=0;f<VF_FDS;f++)if(s->slots[p][f].cloexec)pf_close(s,sv,t,p,f);
}
static inline void pf_sync(struct pf_ofd *o,struct vf_fd *d){d->pos=o->pos;d->flags=o->flags;}
static inline void pf_commit(struct pf_ofd *o,const struct vf_fd *d){o->pos=d->pos;}
static inline int pf_hold_fd(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned p,unsigned f,struct pf_hold *h){
    struct pf_ofd *o=pf_get(s,t,p,f);if(!o)return -9;
    struct vf_fd *d=&t->fd[f];pf_sync(o,d);
    struct sv_pipe *pipe=sv_pipe_get(sv,d->node);
    struct sv_pty *pty=sv_pty_get(sv,d->node);
    struct sl_pair *sock=sv_socket_get(sv,d->node);
    struct sm_file *mem=sv_memory_get(sv,d->node);
    struct nf_socket *inet=sv_netfd_get(sv,d->node);
    if(sock){int rc=sl_ref(sock,sv_socket_side(d->node));if(rc)return rc;}
    if(mem){int rc=sm_ref(mem);if(rc)return rc;}
    if(inet){int rc=nf_ref(inet);if(rc)return rc;}
    struct nd_object *nd=sv_notify_get(sv,d->node);if(nd){int rc=nd_ref(nd);if(rc)return rc;}
    if(pipe){if(d->flags==VF_READ)pipe->readers++;else if(d->flags==VF_WRITE)pipe->writers++;}
    if(pty)pty->refs[sv_pty_side(d->node)]++;
    *h=(struct pf_hold){*d,s->slots[p][f].index};o->refs++;
    return 0;
}
static inline void pf_hold_drop(struct pf_state *s,struct sv_state *sv,struct pf_hold *h){
    if(h->index){pf_unref(s,h->index);pf_release(s,sv,&h->fd);h->index=0;}
}
static inline void pf_install(struct pf_state *s,struct vf_table *dst,unsigned p,unsigned f,struct pf_hold *h,unsigned clo){
    dst->fd[f]=h->fd;s->slots[p][f]=(struct pf_slot){h->index,(uint8_t)clo};*h=(struct pf_hold){0};
}
static inline int pf_dup(struct pf_state *s,struct sv_state *sv,struct vf_table *src,struct vf_table *dst,unsigned p,unsigned q,unsigned f,unsigned g,unsigned clo){
    if(f>=VF_FDS||!src->fd[f].node||g>=VF_FDS)return -9;
    if(p==q&&f==g)return (int)g;
    struct pf_hold h;int rc=pf_hold_fd(s,sv,src,p,f,&h);if(rc)return rc;
    pf_close(s,sv,dst,q,g);
    pf_install(s,dst,q,g,&h,clo);return (int)g;
}
/* Directed graph of queued socket references, conservatively at pair
 * granularity. Reject cycles before taking references. This makes last
 * endpoint close deterministically reclaim every in-flight descriptor. */
static inline int pf_anc_reaches(const struct pf_state *s,unsigned from,unsigned target,unsigned visited){
    unsigned pending=1u<<from;
    while(pending){
        unsigned n=(unsigned)__builtin_ctz(pending);pending&=~(1u<<n);
        if(n==target)return 1;
        if(visited&(1u<<n))continue;
        visited|=1u<<n;
        for(unsigned side=0;side<2;side++){
            const struct pf_anc_queue *q=&s->anc[n][side];
            for(unsigned j=0;j<q->count;j++){
                const struct pf_anc *a=&q->record[(q->head+j)%PF_ANC_SLOTS];
                for(unsigned k=0;k<a->count;k++){
                    unsigned node=a->held[k].fd.node;
                    if(a->held[k].index&&sv_issocket(node))pending|=1u<<((node-SV_SOCKET_BASE)/2);
                }
            }
        }
        pending&=~visited;
    }
    return 0;
}
static inline int pf_send_rights(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned proc,unsigned node,const uint8_t *buf,unsigned n,const int32_t *fds,unsigned count){
    struct sl_pair *pair=sv_socket_get(sv,node);
    if(!pair)return -88;
    if(pair->mode!=SL_CONNECTED)return -107;
    unsigned side=sv_socket_side(node),which=(node-SV_SOCKET_BASE)/2;
    if(pair->mode!=SL_CONNECTED)return -107;
    if(!count)return sl_write(pair,side,buf,n);
    if(!n||count>VM_SCM_FDS)return -22;
    if(pair->write_closed[side]||!pair->refs[side^1]||pair->read_closed[side^1])return -32;
    struct pf_anc_queue *q=&s->anc[which][side^1];
    if(q->count==PF_ANC_SLOTS||pair->input[side^1].count==SL_CAP)return -11;
    for(unsigned j=0;j<count;j++){
        int f=fds[j];if(f<0||(unsigned)f>=VF_FDS||!t->fd[f].node)return -9;
        unsigned d=t->fd[f].node;
        /* Limit transfers to objects with independent reference lifetimes.
         * Disk files are intentionally unsupported until VFS inode leases. */
        if(!sv_isstream(d)&&!sv_ismemory(d))return -95;
        if(sv_issocket(d)){if(sv_socket_get(sv,d)->mode!=SL_CONNECTED)return -95;
            if(pf_anc_reaches(s,(d-SV_SOCKET_BASE)/2,which,0))return -40;}
    }
    struct pf_anc *a=&q->record[(q->head+q->count)%PF_ANC_SLOTS];
    *a=(struct pf_anc){.at=pair->input[side^1].write_seq};
    for(unsigned j=0;j<count;j++){
        int rc=pf_hold_fd(s,sv,t,proc,(unsigned)fds[j],&a->held[j]);
        if(rc){while(a->count)pf_hold_drop(s,sv,&a->held[--a->count]);return rc;}
        a->count++;
    }
    int rc=sl_write(pair,side,buf,n);
    if(rc<=0){while(a->count)pf_hold_drop(s,sv,&a->held[--a->count]);return rc;}
    q->count++;return rc;
}
/* Plain reads discard any rights whose associated stream byte is
 * consumed. recvmsg delivers at most one ancillary record per call.
 * No payload is consumed on an unsupported peek of a rights record. */
static inline int pf_recv_rights(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned proc,unsigned node,uint8_t *buf,unsigned n,unsigned peek,unsigned control,int32_t *fds,unsigned *count,unsigned clo,unsigned *result_flags){
    struct sl_pair *pair=sv_socket_get(sv,node);if(!pair)return -88;
    if(pair->mode!=SL_CONNECTED)return -107;
    unsigned side=sv_socket_side(node),which=(node-SV_SOCKET_BASE)/2;
    struct sl_ring *r=&pair->input[side];struct pf_anc_queue *q=&s->anc[which][side];
    unsigned capacity=count?*count:0;if(count)*count=0;if(result_flags)*result_flags=0;
    if(control&&q->count&&n){
        struct pf_anc *a=&q->record[q->head];uint64_t distance=a->at-r->read_seq;
        if(distance&&distance<n)n=(unsigned)distance;
        if(!distance){
            if(peek)return -95;
            if(q->count>1){uint64_t next=q->record[(q->head+1)%PF_ANC_SLOTS].at-r->read_seq;if(next<n)n=(unsigned)next;}
        }
    }
    int rc=sl_read(pair,side,buf,n,peek);
    if(rc<=0||peek)return rc;
    while(q->count&&(int64_t)(r->read_seq-q->record[q->head].at)>0){
        struct pf_anc *a=&q->record[q->head];
        if(control){
            unsigned installed=0;
            for(unsigned j=0;j<a->count&&installed<capacity;j++){
                unsigned f=0;while(f<VF_FDS&&t->fd[f].node)f++;
                if(f==VF_FDS)break;
                pf_install(s,t,proc,f,&a->held[j],clo);fds[installed++]=(int32_t)f;
            }
            if(count)*count=installed;
            if(result_flags&&installed<a->count)*result_flags|=VM_MSG_CTRUNC;
        }
        pf_anc_pop(s,sv,q);
        if(control)break;
    }
    return rc;
}
static inline int pf_fcntl(struct pf_state *s,struct sv_state *sv,struct vf_table *t,unsigned p,unsigned f,uint64_t cmd,uint64_t arg){
    struct pf_ofd *o=pf_get(s,t,p,f);
    if(!o)return -9;
    switch(cmd){
    case VM_F_DUPFD:case VM_F_DUPFD_CLOEXEC:{
        if(arg>=VF_FDS)return -22;unsigned g=(unsigned)arg;
        while(g<VF_FDS&&t->fd[g].node)g++;
        return g==VF_FDS?-24:pf_dup(s,sv,t,t,p,p,f,g,cmd==VM_F_DUPFD_CLOEXEC);
    }
    case VM_F_GETFD:return s->slots[p][f].cloexec;
    case VM_F_SETFD:if(arg&~(uint64_t)VM_FD_CLOEXEC)return -22;s->slots[p][f].cloexec=(uint8_t)arg;return 0;
    case VM_F_GETFL:return (int)((o->flags&3u)-1u)|((o->flags&VF_APPEND)?VM_FL_APPEND:0)|(o->nonblock?VM_FL_NONBLOCK:0);
    case VM_F_SETFL:
        if(arg&~(uint64_t)(3u|VM_FL_APPEND|VM_FL_NONBLOCK|0400000u))return -95;
        if((arg&VM_FL_APPEND)&&(!(o->flags&VF_WRITE)||sv_isstream(t->fd[f].node)))return -95;
        o->flags=(o->flags&~VF_APPEND)|((arg&VM_FL_APPEND)?VF_APPEND:0);
        o->nonblock=!!(arg&VM_FL_NONBLOCK);return 0;
    default:return -38;
    }
}
static inline unsigned pf_stream_poll(struct sv_state *s,const struct vf_fd *d){
    struct nf_socket *inet=sv_netfd_get(s,d->node);if(inet)return nf_poll(inet,s->net);
    struct sl_pair *sock=sv_socket_get(s,d->node);if(sock)return sl_poll(sock,sv_socket_side(d->node));
    struct sv_pipe *p=sv_pipe_get(s,d->node);unsigned rc=0;
    if(p){
        if(d->flags&VF_READ){if(p->count)rc|=VM_POLLIN;if(!p->writers)rc|=VM_POLLHUP;}
        if(d->flags&VF_WRITE){if(!p->readers)rc|=VM_POLLERR;else if(p->count<SV_CAP)rc|=VM_POLLOUT;}
        return rc;
    }
    struct sv_pty *q=sv_pty_get(s,d->node);
    if(!q)return VM_POLLNVAL;
    unsigned side=sv_pty_side(d->node);
    if(d->flags&VF_READ){if(side==1&&(q->attr.flags&VM_TTY_ICANON)){
        if(q->ready||(!q->refs[0]&&q->edit_len))rc|=VM_POLLIN;
    }else if(q->to[side].count)rc|=VM_POLLIN;}
    if(!q->refs[side^1])rc|=VM_POLLHUP;
    else if((d->flags&VF_WRITE)&&q->to[side^1].count<SV_CAP&&
        !(side==0&&(q->attr.flags&VM_TTY_ICANON)&&q->ready)&&
        !(side==0&&(q->attr.flags&VM_TTY_ECHO)&&SV_CAP-q->to[0].count<3))rc|=VM_POLLOUT;
    return rc;
}
#endif
