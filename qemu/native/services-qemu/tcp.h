/* SPDX-License-Identifier: GPL-3.0-only */
/* Included by net.h after Ethernet, ARP and IPv4 helpers. Caller serializes
 * all access under scheduler lock. 100 ticks/sec. Bounded outbound TCP
 * profile: one outstanding segment, in-order receive, bounded listen, no IPv6. */
#ifndef VIBE_TCP_H
#define VIBE_TCP_H
#define VT_FIN 1u
#define VT_SYN 2u
#define VT_RST 4u
#define VT_PSH 8u
#define VT_ACK 16u
#define VT_TAG (1ULL<<40)
#define VT_RETRY 50u
#define VT_TIMEOUT 1500u
#define VT_IDLE 6000u
#define VT_SYN_SENT 1u
#define VT_OPEN 2u
#define VT_LAST_ACK 3u
#define VT_ERROR 4u
#define VT_SYN_RCVD 5u
#define VT_FIN_WAIT 6u
#define VT_TIME_WAIT 7u
#define VT_LISTEN_TAG (1ULL<<41)
static inline void vt_reset(struct vn_tcp *s){uint32_t gen=s->generation;for(size_t i=0;i<sizeof(*s);i++)((uint8_t*)s)[i]=0;s->generation=gen;}
static inline struct vn_tcp *vt_socket(struct vn_net *n,unsigned owner,uint64_t h){unsigned slot=(unsigned)(h&255);if(!(h&VT_TAG)||h>>41||!slot||slot>VN_TCP_SOCKETS)return 0;struct vn_tcp *s=&n->tcp[slot-1];return s->owner==owner+1&&(!s->parent||s->accepted)&&s->generation==(uint32_t)((h>>8)&UINT32_MAX)?s:0;}
static inline int vt_port_used(struct vn_net *n,unsigned port){for(unsigned i=0;i<VN_TCP_LISTENERS;i++)if(n->listeners[i].owner&&n->listeners[i].port==port)return 1;for(unsigned i=0;i<VN_TCP_SOCKETS;i++)if(n->tcp[i].state&&n->tcp[i].local==port)return 1;return 0;}
static inline unsigned vt_window(const struct vn_tcp *s){return s->eof?0:VN_TCP_RX-s->count;}
static inline int vt_emit(struct vn_net *n,struct vn_tcp *s,unsigned flags,uint32_t seq,const uint8_t *data,unsigned len){uint8_t frame[VN_FRAME],mac[6];int r=vn_route(n,s->address,mac);if(r)return r;unsigned hdr=flags&VT_SYN?24:20;vn_eth(n,frame,mac,0x800);vn_ip_header(n,frame+14,s->address,6,hdr+len);uint8_t *t=frame+34;for(unsigned i=0;i<hdr;i++)t[i]=0;vn_w16(t,s->local);vn_w16(t+2,s->remote);vn_w32(t+4,seq);if(flags&VT_ACK)vn_w32(t+8,s->rcv);t[12]=(uint8_t)(hdr/4*16);t[13]=(uint8_t)flags;vn_w16(t+14,(uint16_t)vt_window(s));if(flags&VT_SYN){t[20]=2;t[21]=4;vn_w16(t+22,VM_TCP_IO_MAX);}if(len)vn_copy(t+hdr,data,len);vn_w16(t+16,vn_checksum(vn_sum(vn_pseudo(n->info.address,s->address,6,hdr+len),t,hdr+len)));return vn_emit(n,frame,34+hdr+len);}
static inline void vt_fail(struct vn_tcp *s,int error){if(!s->owner||(s->parent&&!s->accepted)){vt_reset(s);return;}s->state=VT_ERROR;s->error=error;s->pending=s->ack_pending=s->sent=0;s->txlen=0;}
static inline void vt_queue(struct vn_net *n,struct vn_tcp *s,unsigned flags,unsigned len){s->pending=flags;s->txlen=len;s->sent=s->attempts=0;s->retry_at=n->tcp_now;s->deadline=n->tcp_now+VT_TIMEOUT;s->next=s->una+len+((flags&(VT_SYN|VT_FIN))?1u:0u);}
static inline void vt_poll(struct vn_net *n,uint64_t tick){n->tcp_now=tick;for(unsigned i=0;i<VN_TCP_SOCKETS;i++){struct vn_tcp *s=&n->tcp[i];if(!s->state||s->state==VT_ERROR)continue;if(s->state==VT_TIME_WAIT&&tick>=s->idle){vt_reset(s);continue;}
 if((s->pending&&tick>=s->deadline)||(!s->pending&&tick>=s->idle)){vt_fail(s,-110);continue;}
 if(s->pending&&tick>=s->retry_at){int r=vt_emit(n,s,s->pending,s->una,s->tx,s->txlen);if(!r){s->sent=1;s->ack_pending=0;unsigned shift=s->attempts<2?s->attempts:2;s->attempts++;s->retry_at=tick+(VT_RETRY<<shift);}else if(r==-11){s->retry_at=tick+10;}else vt_fail(s,r);}
 if((s->state==VT_OPEN||s->state==VT_FIN_WAIT||s->state==VT_TIME_WAIT)&&s->ack_pending){/* ACK sequence must not claim unsent bytes. */uint32_t seq=s->sent?s->next:s->una;int r=vt_emit(n,s,VT_ACK,seq,0,0);if(!r)s->ack_pending=0;else if(r!=-11)vt_fail(s,r);}
 }}
/* QEMU only. Map bridge-issued DNS aliases to loopback listeners.
 * The application retains the hostname for SNI and certificate checks. */
#ifndef VM_TARGET_PI
static unsigned vm_web_relay;
#endif
static inline int64_t vt_connect(struct vn_net *n,unsigned owner,uint32_t address,unsigned port,uint32_t iss,uint32_t random_port){
#ifndef VM_TARGET_PI
 if(vm_web_relay && (address>>16)==0xc612u){
     unsigned base=address&65535u;
     if(base<1024 || base>=65535 || (port!=80 && port!=443))return -101;
     address=VM_IPV4(10,0,2,2);
     port=base+(port==443);
 }
#endif
 if(!n->send)return -19;if(n->dhcp.state==VM_DHCP_DISCOVER||n->dhcp.state==VM_DHCP_REQUEST)return -16;if(!n->info.address)return -101;if(!address||address==UINT32_MAX||(address>>28)>=14||address==n->info.address||!port||port>65535)return -22;unsigned local=49152u+(random_port&16383u);for(unsigned i=0;i<=VN_TCP_SOCKETS&&vt_port_used(n,local);i++)local=49152u+((local-49152u+1u)&16383u);if(vt_port_used(n,local))return -98;for(unsigned i=0;i<VN_TCP_SOCKETS;i++){struct vn_tcp *s=&n->tcp[i];if(s->state||s->generation==UINT32_MAX)continue;vt_reset(s);s->generation++;s->owner=owner+1;s->address=address;s->local=(uint16_t)local;s->remote=(uint16_t)port;s->state=VT_SYN_SENT;s->una=iss;s->mss=536;s->idle=n->tcp_now+VT_IDLE;vt_queue(n,s,VT_SYN,0);return (int64_t)(VT_TAG|((uint64_t)s->generation<<8)|(i+1));}return -24;}
/* Separate tagged handles prevent confusing listeners with stream handles. */
static inline struct vn_listener *vt_listener(struct vn_net *n,unsigned owner,uint64_t h){unsigned slot=(unsigned)(h&255);if(!(h&VT_LISTEN_TAG)||(h&VT_TAG)||h>>42||!slot||slot>VN_TCP_LISTENERS)return 0;struct vn_listener *l=&n->listeners[slot-1];return l->owner==owner+1&&l->generation==(uint32_t)(h>>8)?l:0;}
static inline int64_t vt_listen(struct vn_net *n,unsigned owner,unsigned port){if(!n->send)return -19;if(n->dhcp.state==VM_DHCP_DISCOVER||n->dhcp.state==VM_DHCP_REQUEST)return -16;if(!n->info.address)return -101;if(!port||port>65535)return -22;if(vt_port_used(n,port))return -98;for(unsigned i=0;i<VN_TCP_LISTENERS;i++){struct vn_listener *l=&n->listeners[i];if(l->owner||l->generation==UINT32_MAX)continue;l->generation++;l->owner=owner+1;l->port=port;return (int64_t)(VT_LISTEN_TAG|((uint64_t)l->generation<<8)|(i+1));}return -24;}
static inline int64_t vt_accept(struct vn_net *n,unsigned owner,uint64_t h){struct vn_listener *l=vt_listener(n,owner,h);if(!l)return -9;unsigned parent=(unsigned)(l-n->listeners)+1;for(unsigned i=0;i<VN_TCP_SOCKETS;i++){struct vn_tcp *s=&n->tcp[i];if(s->state==VT_OPEN&&s->parent==parent&&!s->accepted&&s->owner==owner+1){s->accepted=1;s->parent=0;return (int64_t)(VT_TAG|((uint64_t)s->generation<<8)|(i+1));}}return -11;}
static inline int vt_listener_close(struct vn_net *n,unsigned owner,uint64_t h){struct vn_listener *l=vt_listener(n,owner,h);if(!l)return -9;unsigned parent=(unsigned)(l-n->listeners)+1;for(unsigned i=0;i<VN_TCP_SOCKETS;i++)if(n->tcp[i].parent==parent&&!n->tcp[i].accepted)vt_reset(&n->tcp[i]);l->owner=l->port=0;return 0;}
static inline int vt_drain(struct vn_net *n,unsigned owner,uint64_t h){struct vn_tcp *s=vt_socket(n,owner,h);if(!s)return -9;if(s->state==VT_ERROR)return s->error;return s->state==VT_OPEN&&!s->pending?1:0;}
static inline int vt_status(struct vn_net *n,unsigned owner,uint64_t h){struct vn_tcp *s=vt_socket(n,owner,h);if(!s)return -9;if(s->state==VT_ERROR)return s->error;return s->state==VT_OPEN?1:0;}
static inline int vt_write(struct vn_net *n,unsigned owner,uint64_t h,const uint8_t *p,unsigned len){struct vn_tcp *s=vt_socket(n,owner,h);if(!s)return -9;if(s->state==VT_ERROR)return s->error;if(s->state!=VT_OPEN||s->pending)return -11;if(!len)return 0;if(s->eof)return -32;if(len>VM_TCP_IO_MAX)return -22;if(len>s->mss)len=s->mss;if(len>s->peer_window)len=s->peer_window;if(!len)return -11;vn_copy(s->tx,p,len);vt_queue(n,s,VT_ACK|VT_PSH,len);return (int)len;}
/* Copy at most two contiguous spans. Only the raw TCP syscall retains its
 * 1200-byte read limit; the POSIX FD path can drain up to its existing 4 KiB
 * ABI limit. All callers hold the scheduler lock. */
static inline int vt_recv_buffered(struct vn_tcp *s,uint8_t *p,unsigned len,int peek){
    if(s->state==VT_ERROR)return s->error;
    if(!len)return 0;
    if(!s->count)return s->eof?0:-11;
    if(len>s->count)len=s->count;
    unsigned first=VN_TCP_RX-s->head;
    if(first>len)first=len;
    vn_copy(p,s->rx+s->head,first);
    if(len>first)vn_copy(p+first,s->rx,len-first);
    if(!peek){s->head=(s->head+len)&(VN_TCP_RX-1u);s->count-=len;s->ack_pending=1;}
    return (int)len;
}
static inline int vt_read(struct vn_net *n,unsigned owner,uint64_t h,uint8_t *p,unsigned len){
    struct vn_tcp *s=vt_socket(n,owner,h);if(!s)return -9;
    if(s->state==VT_ERROR)return s->error;
    if(len>VM_TCP_IO_MAX)return -22;
    return vt_recv_buffered(s,p,len,0);
}
static inline void vt_rx_append(struct vn_tcp *s,const uint8_t *data,unsigned len){
    if(!len)return;
    unsigned tail=(s->head+s->count)&(VN_TCP_RX-1u),first=VN_TCP_RX-tail;
    if(first>len)first=len;
    vn_copy(s->rx+tail,data,first);
    if(len>first)vn_copy(s->rx,data+first,len-first);
    s->count+=len;
}
static inline void vt_dispose(struct vn_net *n,struct vn_tcp *s){if(s->state==VT_OPEN&&s->eof&&!s->pending&&!s->count){s->owner=0;s->state=VT_LAST_ACK;vt_queue(n,s,VT_FIN|VT_ACK,0);return;}if(s->state==VT_OPEN&&!s->pending&&!s->count&&!s->eof){s->owner=0;s->state=VT_FIN_WAIT;s->idle=n->tcp_now+VT_IDLE;vt_queue(n,s,VT_FIN|VT_ACK,0);return;}if(s->state==VT_OPEN)(void)vt_emit(n,s,VT_RST|VT_ACK,s->sent?s->next:s->una,0,0);vt_reset(s);}
static inline int vt_close(struct vn_net *n,unsigned owner,uint64_t h){if(h&VT_LISTEN_TAG)return vt_listener_close(n,owner,h);struct vn_tcp *s=vt_socket(n,owner,h);if(!s)return -9;vt_dispose(n,s);return 0;}
static inline void vt_close_owner(struct vn_net *n,unsigned owner){for(unsigned j=0;j<VN_TCP_LISTENERS;j++)if(n->listeners[j].owner==owner+1){uint64_t h=VT_LISTEN_TAG|((uint64_t)n->listeners[j].generation<<8)|(j+1);vt_listener_close(n,owner,h);}for(unsigned i=0;i<VN_TCP_SOCKETS;i++)if(n->tcp[i].owner==owner+1){struct vn_tcp *s=&n->tcp[i];if(s->state==VT_OPEN)(void)vt_emit(n,s,VT_RST|VT_ACK,s->sent?s->next:s->una,0,0);vt_reset(s);}}
/* A peer without an MSS option defaults to 536 for IPv4. An advertised
 * larger MSS is honored, bounded by our 1200-byte wire/ABI segment size. */
static inline int vt_options(const uint8_t *t,unsigned hdr,unsigned *mss){
    unsigned seen=0;
    for(unsigned i=20;i<hdr;){
        unsigned kind=t[i++];if(!kind)break;if(kind==1)continue;
        if(i>=hdr)return -22;
        unsigned len=t[i++];if(len<2||len-2>hdr-i)return -22;
        if(kind==2){
            if(len!=4)return -22;
            unsigned x=vn_u16(t+i);if(!x)return -22;
            if(x<*mss)*mss=x;
            seen=1;
        }
        i+=len-2;
    }
    if(!seen&&*mss>536u)*mss=536u;
    return 0;
}
static inline int vt_receive(struct vn_net *n,uint32_t src,const uint8_t *t,unsigned size){if(size<20||vn_checksum(vn_sum(vn_pseudo(src,n->info.address,6,size),t,size)))return -22;unsigned hdr=(t[12]>>4)*4,flags=t[13];if(hdr<20||hdr>size||(t[12]&15)||(flags&0xe0))return -22;unsigned len=size-hdr;uint32_t seq=vn_u32(t+4),ack=vn_u32(t+8);struct vn_tcp *s=0;for(unsigned i=0;i<VN_TCP_SOCKETS;i++){struct vn_tcp *p=&n->tcp[i];if(p->state&&p->state!=VT_ERROR&&p->address==src&&p->remote==vn_u16(t)&&p->local==vn_u16(t+2)){s=p;break;}}if(!s){if(flags!=VT_SYN||len||!vn_u16(t)||!n->iss_count)return -2;unsigned mss=VM_TCP_IO_MAX;if(vt_options(t,hdr,&mss))return -22;for(unsigned j=0;j<VN_TCP_LISTENERS;j++){struct vn_listener *l=&n->listeners[j];if(!l->owner||l->port!=vn_u16(t+2))continue;for(unsigned i=0;i<VN_TCP_SOCKETS;i++){struct vn_tcp *p=&n->tcp[i];if(p->state||p->generation==UINT32_MAX)continue;vt_reset(p);p->generation++;p->parent=j+1;p->owner=l->owner;p->state=VT_SYN_RCVD;p->address=src;p->local=(uint16_t)l->port;p->remote=vn_u16(t);p->mss=(uint16_t)mss;p->una=n->iss_pool[--n->iss_count];n->iss_pool[n->iss_count]=0;p->rcv=seq+1;p->peer_window=vn_u16(t+14);p->idle=n->tcp_now+VT_IDLE;vt_queue(n,p,VT_SYN|VT_ACK,0);return 0;}return -24;}return -2;}
 if(s->state==VT_SYN_RCVD){if(flags==VT_SYN&&seq+1==s->rcv&&!len){s->retry_at=n->tcp_now;return 0;}if((flags&VT_RST)&&seq==s->rcv){vt_reset(s);return 0;}if(!s->sent||!(flags&VT_ACK)||(flags&(VT_SYN|VT_RST))||ack!=s->next||seq!=s->rcv)return -22;s->state=VT_OPEN;s->una=ack;s->pending=s->sent=0;s->peer_window=vn_u16(t+14);s->idle=n->tcp_now+VT_IDLE;}
 if(s->state==VT_SYN_SENT){if(!s->sent||!(flags&VT_ACK)||ack!=s->next)return -22;if(flags&VT_RST){vt_fail(s,-111);return 0;}if(flags!=(VT_SYN|VT_ACK)||len)return -22;unsigned mss=VM_TCP_IO_MAX;if(vt_options(t,hdr,&mss))return -22;s->mss=(uint16_t)mss;s->una=ack;s->pending=s->sent=0;s->rcv=seq+1;s->state=VT_OPEN;s->peer_window=vn_u16(t+14);s->ack_pending=1;s->idle=n->tcp_now+VT_IDLE;return 0;}
 if(s->state==VT_TIME_WAIT){if((flags&VT_FIN)&&seq+len+1==s->rcv)s->ack_pending=1;return 0;}
 if(flags&VT_RST){if(seq==s->rcv)vt_fail(s,-104);else s->ack_pending=1;return 0;}
 if((flags&VT_SYN)||!(flags&VT_ACK)){s->ack_pending=1;return -22;}
 /* Do not accept ACKs for unsent bytes or a segment outside our receive sequence. */
 int32_t delta=(int32_t)(seq-s->rcv);if(delta>0||(delta<0&&(uint32_t)(s->rcv-seq)>len+((flags&VT_FIN)?1u:0u))){s->ack_pending=1;return 0;}
 unsigned acknowledged=ack-s->una,flight=s->sent?s->next-s->una:0;if((int32_t)acknowledged>0&&acknowledged>flight){s->ack_pending=1;return -22;}
 if((int32_t)acknowledged>=0){s->peer_window=vn_u16(t+14);if(acknowledged){s->una=ack;if(ack==s->next){s->pending=s->sent=s->txlen=0;if(s->state==VT_LAST_ACK){vt_reset(s);return 0;}}else{if(acknowledged>s->txlen)return -22;for(unsigned i=acknowledged;i<s->txlen;i++)s->tx[i-acknowledged]=s->tx[i];s->txlen-=acknowledged;}}}
 if(s->state==VT_FIN_WAIT){
    /* The local reader is gone. Consume in-order final bytes (e.g. TLS
       close_notify) exactly once, including a FIN coalesced with data. */
    unsigned overlap=(unsigned)(s->rcv-seq);
    if(!s->eof && overlap<=len && len-overlap<=vt_window(s)){
        s->rcv+=len-overlap;
        if(flags&VT_FIN){s->rcv++;s->eof=1;}
    }
    if(len||(flags&VT_FIN))s->ack_pending=1;
    if(s->eof&&!s->pending){s->state=VT_TIME_WAIT;s->idle=n->tcp_now+200;}
    return 0;
 }
 s->idle=n->tcp_now+VT_IDLE;if(s->state==VT_LAST_ACK){if(flags&VT_FIN)s->retry_at=n->tcp_now;return 0;}
 unsigned skip=delta<0?(unsigned)(s->rcv-seq):0;if(skip>len){s->ack_pending=1;return 0;}unsigned fresh=len-skip;if(s->eof||fresh>vt_window(s)){if(len||(flags&VT_FIN))s->ack_pending=1;return 0;}
 vt_rx_append(s,t+hdr+skip,fresh);s->rcv+=fresh;if(flags&VT_FIN){s->eof=1;s->rcv++;}if(len||(flags&VT_FIN))s->ack_pending=1;return 0;
}
#endif
