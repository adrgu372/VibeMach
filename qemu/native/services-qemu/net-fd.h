/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_NET_FD_H
#define VM_NET_FD_H
#include "net.h"
#include "abi/socket_calls.h"
#define NF_FILES 32u
#define NF_OWNER_BASE 65536u
struct nf_socket {
    unsigned refs,type,owner,mode,local_port,read_closed,write_closed,error_seen;
    uint64_t handle;
    struct vm_net_addr peer;
};
enum {NF_NEW,NF_BOUND,NF_CONNECTED,NF_LISTEN,NF_CLOSED};
static inline int nf_ref(struct nf_socket *f){if(!f->refs)return -9;if(f->refs==UINT32_MAX)return -23;f->refs++;return 0;}
static inline void nf_drop(struct nf_socket *f,struct vn_net *n){
    if(!f->refs||--f->refs)return;
    if(f->handle){if(f->type==1)vt_close(n,f->owner,f->handle);else vn_close(n,f->owner,f->handle);}
    *f=(struct nf_socket){0};
}
static inline int nf_bind(struct nf_socket *f,struct vn_net *n,struct vm_net_addr a){
    if(f->mode!=NF_NEW)return -22;
    if(a.address&&a.address!=n->info.address)return -99;
    if(f->type==2){int64_t h=vn_bind(n,f->owner,a.port);if(h<0)return (int)h;f->handle=(uint64_t)h;f->local_port=vn_socket(n,f->owner,f->handle)->port;}
    else{if(a.port&&vt_port_used(n,a.port))return -98;f->local_port=a.port;}
    f->mode=NF_BOUND;return 0;
}
static inline int nf_udp_ready(struct nf_socket *f,struct vn_net *n){
    if(f->type!=2)return -95;
    if(f->handle)return vn_socket(n,f->owner,f->handle)?0:-100;
    return nf_bind(f,n,(struct vm_net_addr){0});
}
static inline int nf_connect(struct nf_socket *f,struct vn_net *n,struct vm_net_addr a,uint32_t iss,uint32_t random_port){
    if(!a.address||!a.port)return -22;
    if(f->type==2){int rc=nf_udp_ready(f,n);if(rc)return rc;f->peer=a;f->mode=NF_CONNECTED;return 0;}
    if(f->mode==NF_CONNECTED){
        int rc=vt_status(n,f->owner,f->handle);
        return rc>0?-106:rc==0?-114:rc;
    }
    if(f->mode!=NF_NEW)return -95; /* explicit local TCP bind only supports listen */
    int64_t h=vt_connect(n,f->owner,a.address,a.port,iss,random_port);
    if(h<0)return (int)h;
    f->handle=(uint64_t)h;f->peer=a;f->mode=NF_CONNECTED;
    return -115;
}
static inline int nf_listen(struct nf_socket *f,struct vn_net *n){
    if(f->type!=1||f->mode!=NF_BOUND)return -95;
    unsigned port=f->local_port;
    if(!port){for(unsigned j=0;j<=VN_TCP_SOCKETS+VN_TCP_LISTENERS;j++){port=n->ephemeral++;if(n->ephemeral<49152)n->ephemeral=49152;if(!vt_port_used(n,port))break;}}
    int64_t h=vt_listen(n,f->owner,port);if(h<0)return (int)h;
    f->handle=(uint64_t)h;f->local_port=port;f->mode=NF_LISTEN;return 0;
}
static inline int nf_accept(struct nf_socket *listener,struct nf_socket *result,struct vn_net *n){
    if(listener->type!=1||listener->mode!=NF_LISTEN)return -22;
    int64_t h=vt_accept(n,listener->owner,listener->handle);if(h<0)return (int)h;
    struct vn_tcp *s=vt_socket(n,listener->owner,(uint64_t)h);
    if(!s)return -5;
    s->owner=result->owner+1;
    result->handle=(uint64_t)h;result->mode=NF_CONNECTED;result->local_port=s->local;
    result->peer=(struct vm_net_addr){.address=s->address,.port=s->remote};return 0;
}
static inline int nf_getname(struct nf_socket *f,struct vn_net *n,unsigned peer,struct vm_net_addr *a){
    if(peer){if(f->mode!=NF_CONNECTED||(f->type==1&&vt_status(n,f->owner,f->handle)<=0))return -107;*a=f->peer;return 0;}
    *a=(struct vm_net_addr){.address=f->mode==NF_NEW?0:n->info.address,.port=(uint16_t)f->local_port};
    if(f->type==1&&f->handle&&f->mode==NF_CONNECTED){struct vn_tcp *s=vt_socket(n,f->owner,f->handle);if(!s)return -100;a->port=s->local;}
    return 0;
}
static inline int nf_shutdown(struct nf_socket *f,struct vn_net *n,unsigned how){
    if(how>2)return -22;
    if(f->mode!=NF_CONNECTED)return -107;
    if(f->type==1&&how!=2)return -95; /* native TCP does not implement independent FIN yet */
    if(how==0||how==2)f->read_closed=1;
    if(how==1||how==2)f->write_closed=1;
    if(f->type==1){vt_close(n,f->owner,f->handle);f->handle=0;f->mode=NF_CLOSED;}
    return 0;
}
static inline int nf_io(struct nf_socket *f,struct vn_net *n,uint8_t *buf,unsigned len,unsigned direction,unsigned flags,struct vm_net_addr *peer,unsigned has_peer,unsigned *result_flags){
    if(result_flags)*result_flags=0;
    if(f->type==1){
        if(direction==VM_SOCK_RECV&&f->read_closed)return 0;
        if(direction==VM_SOCK_SEND&&f->write_closed)return -32;
        if(f->mode!=NF_CONNECTED)return -107;
        if(has_peer&&direction==VM_SOCK_SEND)return -106;
        if( len>VM_TCP_IO_MAX)len=VM_TCP_IO_MAX;
        struct vn_tcp *s=vt_socket(n,f->owner,f->handle);if(!s)return -100;
        if(peer&&direction==VM_SOCK_RECV)*peer=f->peer;
        if(direction==VM_SOCK_RECV&&(flags&VM_MSG_PEEK)){
            if(s->state==VT_ERROR)return s->error;
            if(!len)return 0;
            if(!s->count)return s->eof?0:-11;
            if(len>s->count)len=s->count;
            for(unsigned j=0;j<len;j++)buf[j]=s->rx[(s->head+j)%VN_TCP_RX];
            return (int)len;
        }
        return direction==VM_SOCK_SEND?vt_write(n,f->owner,f->handle,buf,len):vt_read(n,f->owner,f->handle,buf,len);
    }
    if(direction==VM_SOCK_SEND&&f->write_closed)return -32;
    if(direction==VM_SOCK_RECV&&f->read_closed)return 0;
    int rc=nf_udp_ready(f,n);if(rc)return rc;
    if(direction==VM_SOCK_SEND){
        if(len>VM_UDP_MAX)return -90;
        struct vm_net_addr a=has_peer&&peer?*peer:f->peer;
        if(!a.address||!a.port)return -89;
        struct vm_udp_packet p={.address=a.address,.port=a.port,.length=(uint16_t)len};
        vn_copy(p.bytes,buf,len);return vn_udp_send(n,f->owner,f->handle,&p);
    }
    struct vn_socket *s=vn_socket(n,f->owner,f->handle);if(!s)return -100;
    while(s->count){
        struct vm_udp_packet *p=&s->packets[s->head];
        if(f->mode==NF_CONNECTED&&(p->address!=f->peer.address||p->port!=f->peer.port)){
            s->head=(s->head+1)%VN_PACKETS;s->count--;continue;
        }
        unsigned k=len>p->length?p->length:len;vn_copy(buf,p->bytes,k);if(k<p->length&&result_flags)*result_flags|=VM_MSG_TRUNC;
        if(peer)*peer=(struct vm_net_addr){.address=p->address,.port=p->port};
        if(!(flags&VM_MSG_PEEK)){s->head=(s->head+1)%VN_PACKETS;s->count--;}
        return (int)k;
    }
    return -11;
}
static inline unsigned nf_poll(struct nf_socket *f,struct vn_net *n){
    if(f->mode==NF_CLOSED)return VM_POLLIN|VM_POLLOUT|VM_POLLHUP;
    if(f->type==2){
        if(!f->handle)return VM_POLLOUT;
        struct vn_socket *s=vn_socket(n,f->owner,f->handle);if(!s)return VM_POLLERR|VM_POLLHUP;
        unsigned in=0;
        for(unsigned j=0;j<s->count;j++){
            const struct vm_udp_packet *p=&s->packets[(s->head+j)%VN_PACKETS];
            if(f->mode!=NF_CONNECTED||(p->address==f->peer.address&&p->port==f->peer.port)){in=1;break;}
        }
        return VM_POLLOUT|((in||f->read_closed)?VM_POLLIN:0);
    }
    if(f->mode==NF_LISTEN){
        struct vn_listener *l=vt_listener(n,f->owner,f->handle);if(!l)return VM_POLLERR|VM_POLLHUP;
        unsigned parent=(unsigned)(l-n->listeners)+1;
        for(unsigned j=0;j<VN_TCP_SOCKETS;j++){struct vn_tcp *s=&n->tcp[j];if(s->state==VT_OPEN&&s->parent==parent&&!s->accepted&&s->owner==f->owner+1)return VM_POLLIN;}
        return 0;
    }
    if(f->mode!=NF_CONNECTED)return 0;
    struct vn_tcp *s=vt_socket(n,f->owner,f->handle);if(!s||s->state==VT_ERROR)return VM_POLLIN|VM_POLLOUT|VM_POLLERR|VM_POLLHUP;
    if(s->state!=VT_OPEN)return 0;
    return ((s->count||s->eof)?VM_POLLIN:0)|(s->eof?VM_POLLRDHUP:0)|((s->eof||(!s->pending&&s->peer_window))?VM_POLLOUT:0);
}
static inline int nf_option(struct nf_socket *f,struct vn_net *n,unsigned opt){
    switch(opt){
    case VM_SOCK_TYPE:return (int)f->type;
    case VM_SOCK_DOMAIN:return 2;
    case VM_SOCK_PROTOCOL:return f->type==1?6:17;
    case VM_SOCK_SNDBUF:return f->type==1?VM_TCP_IO_MAX:VM_UDP_MAX;
    case VM_SOCK_RCVBUF:return f->type==1?VN_TCP_RX:VN_PACKETS*VM_UDP_MAX;
    case VM_SOCK_ERROR:
        if(!f->handle||f->error_seen)return 0;
        if(f->type==1&&f->mode==NF_CONNECTED){
            int r=vt_status(n,f->owner,f->handle);if(r<0){f->error_seen=1;return r==-9?100:-r;}
        }
        if(f->type==2&&!vn_socket(n,f->owner,f->handle)){f->error_seen=1;return 100;}
        return 0;
    default:return -92;
    }
}
#endif
