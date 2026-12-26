#ifndef VIBE_NET_H
#define VIBE_NET_H
#include <stdint.h>
#include <stddef.h>
#include "abi/network_calls.h"
#define VN_FRAME 1514u
#define VN_SOCKETS 16u
#define VN_PACKETS 4u
#define VN_ARP 4u
#define VN_TCP_SOCKETS 64u
#define VN_TCP_RX 16384u
_Static_assert(VN_TCP_RX<=65535u && (VN_TCP_RX&(VN_TCP_RX-1u))==0, "TCP window must fit wire field and ring");
struct vn_tcp {uint32_t generation,address,una,next,rcv;unsigned parent,accepted;uint64_t retry_at,deadline,idle;unsigned owner,state,pending,sent,attempts,ack_pending,eof,head,count,txlen,peer_window;uint16_t local,remote,mss;int error;uint8_t rx[VN_TCP_RX],tx[VM_TCP_IO_MAX];};
struct vn_socket {unsigned owner,port;uint32_t generation;unsigned head,count;struct vm_udp_packet packets[VN_PACKETS];};
struct vn_neighbor {uint32_t ip;uint8_t mac[6];uint8_t valid,pending;};
struct vn_dhcp {uint32_t xid,offer,offer_server,dns,server;uint64_t retry_at,deadline,lease_until;unsigned state,bound,attempts;int error;};
#define VN_TCP_LISTENERS 2u
struct vn_listener {uint32_t generation;unsigned owner,port;};
struct vn_net {struct vn_listener listeners[VN_TCP_LISTENERS];uint32_t iss_pool[4];unsigned iss_count;struct vm_net_info info,static_info;struct vn_dhcp dhcp;struct vn_tcp tcp[VN_TCP_SOCKETS];uint64_t tcp_now;struct vn_socket sockets[VN_SOCKETS];struct vn_neighbor arp[VN_ARP];unsigned arp_next;uint16_t ipid,ephemeral;unsigned dropped,rx,tx;void *context;int (*send)(void *,const uint8_t *,unsigned);};
static inline uint16_t vn_u16(const uint8_t *p){return (uint16_t)((uint16_t)p[0]<<8|p[1]);}
static inline uint32_t vn_u32(const uint8_t *p){return (uint32_t)vn_u16(p)<<16|vn_u16(p+2);}
static inline void vn_w16(uint8_t *p,uint16_t v){p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static inline void vn_w32(uint8_t *p,uint32_t v){vn_w16(p,(uint16_t)(v>>16));vn_w16(p+2,(uint16_t)v);}
static inline void vn_copy(uint8_t *d,const uint8_t *s,unsigned n){for(unsigned i=0;i<n;i++)d[i]=s[i];}
static inline int vn_eq(const uint8_t *a,const uint8_t *b,unsigned n){for(unsigned i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static inline uint32_t vn_sum(uint32_t s,const uint8_t *p,unsigned n){while(n>=2){s+=vn_u16(p);p+=2;n-=2;}if(n)s+=(uint32_t)*p<<8;return s;}
static inline uint16_t vn_checksum(uint32_t s){while(s>>16)s=(s&0xffff)+(s>>16);return (uint16_t)~s;}
static inline uint32_t vn_pseudo(uint32_t a,uint32_t b,unsigned proto,unsigned n){return (a>>16)+(a&65535)+(b>>16)+(b&65535)+proto+n;}
static inline int vn_mac_valid(const uint8_t *m){unsigned any=0;for(unsigned i=0;i<6;i++)any|=m[i];return any&&!(m[0]&1);}
static inline int vn_emit(struct vn_net *n,uint8_t *frame,unsigned size){if(!n->send)return -19;if(size<60){for(unsigned i=size;i<60;i++)frame[i]=0;size=60;}int r=n->send(n->context,frame,size);if(!r)n->tx++;return r;}
static inline void vn_eth(struct vn_net *n,uint8_t *frame,const uint8_t *dest,unsigned type){vn_copy(frame,dest,6);vn_copy(frame+6,n->info.mac,6);vn_w16(frame+12,(uint16_t)type);}
static inline void vn_init(struct vn_net *n,const uint8_t mac[6],uint32_t address,uint32_t mask,uint32_t gateway,int (*send)(void*,const uint8_t*,unsigned),void *context){for(size_t i=0;i<sizeof(*n);i++)((uint8_t*)n)[i]=0;n->info.address=address;n->info.netmask=mask;n->info.gateway=gateway;n->ephemeral=49152;n->send=send;n->context=context;vn_copy(n->info.mac,mac,6);n->static_info=n->info;}
static inline struct vn_neighbor *vn_neighbor(struct vn_net *n,uint32_t ip){for(unsigned i=0;i<VN_ARP;i++)if((n->arp[i].valid||n->arp[i].pending)&&n->arp[i].ip==ip)return &n->arp[i];return 0;}
static inline struct vn_neighbor *vn_new_neighbor(struct vn_net *n,uint32_t ip){struct vn_neighbor *a=vn_neighbor(n,ip);if(!a){a=&n->arp[n->arp_next++%VN_ARP];*a=(struct vn_neighbor){.ip=ip,.pending=1};}return a;}
static inline int vn_arp_emit(struct vn_net *n,unsigned op,uint32_t ip,const uint8_t *mac){uint8_t f[60]={0};const uint8_t broadcast[6]={255,255,255,255,255,255};vn_eth(n,f,op==1?broadcast:mac,0x806);uint8_t *a=f+14;vn_w16(a,1);vn_w16(a+2,0x800);a[4]=6;a[5]=4;vn_w16(a+6,(uint16_t)op);vn_copy(a+8,n->info.mac,6);vn_w32(a+14,n->info.address);if(op==2)vn_copy(a+18,mac,6);vn_w32(a+24,ip);return vn_emit(n,f,42);}
static inline int vn_route(struct vn_net *n,uint32_t ip,uint8_t mac[6]){if(!n->info.address)return -101;if(!ip||ip==UINT32_MAX||(ip>>28)==14||ip==n->info.address)return -22;uint32_t hop=(ip&n->info.netmask)==(n->info.address&n->info.netmask)?ip:n->info.gateway;if(!hop)return -101;struct vn_neighbor *a=vn_new_neighbor(n,hop);if(a->valid){vn_copy(mac,a->mac,6);return 0;}int r=vn_arp_emit(n,1,hop,0);return r?r:-11;}
static inline struct vn_socket *vn_socket(struct vn_net *n,unsigned owner,uint64_t handle){unsigned low=(unsigned)(handle&255);if(!low||low>VN_SOCKETS||handle>>40)return 0;struct vn_socket *s=&n->sockets[low-1];return s->owner==owner+1&&s->generation==(uint32_t)(handle>>8)?s:0;}
static inline int vn_port_used(const struct vn_net *n,unsigned port){for(unsigned i=0;i<VN_SOCKETS;i++)if(n->sockets[i].owner&&n->sockets[i].port==port)return 1;return 0;}
static inline int64_t vn_bind(struct vn_net *n,unsigned owner,unsigned port){if(!n->send)return -19;if(n->dhcp.state==VM_DHCP_DISCOVER||n->dhcp.state==VM_DHCP_REQUEST)return -16;if(!n->info.address)return -101;if(port>65535||(port&&port<1024))return -22;if(!port){for(unsigned i=0;i<=VN_SOCKETS;i++){port=n->ephemeral++;if(n->ephemeral<49152)n->ephemeral=49152;if(!vn_port_used(n,port))break;}if(vn_port_used(n,port))return -98;}else if(vn_port_used(n,port))return -98;
 for(unsigned i=0;i<VN_SOCKETS;i++){struct vn_socket *s=&n->sockets[i];if(!s->owner&&s->generation!=UINT32_MAX){s->generation++;s->owner=owner+1;s->port=port;s->head=s->count=0;return ((uint64_t)s->generation<<8)|(i+1);}}return -24;}
static inline int vn_close(struct vn_net *n,unsigned owner,uint64_t handle){struct vn_socket *s=vn_socket(n,owner,handle);if(!s)return -9;s->owner=s->port=s->head=s->count=0;return 0;}
static inline void vn_udp_close_owner(struct vn_net *n,unsigned owner){for(unsigned i=0;i<VN_SOCKETS;i++)if(n->sockets[i].owner==owner+1)n->sockets[i].owner=n->sockets[i].port=n->sockets[i].head=n->sockets[i].count=0;}
static inline void vn_ip_header(struct vn_net *n,uint8_t *ip,uint32_t dest,unsigned proto,unsigned len){for(unsigned i=0;i<20;i++)ip[i]=0;ip[0]=0x45;vn_w16(ip+2,(uint16_t)(20+len));vn_w16(ip+4,++n->ipid);vn_w16(ip+6,0x4000);ip[8]=64;ip[9]=(uint8_t)proto;vn_w32(ip+12,n->info.address);vn_w32(ip+16,dest);vn_w16(ip+10,vn_checksum(vn_sum(0,ip,20)));}
static unsigned vm_dns_bridge_port;
static inline int vn_udp_send(struct vn_net *n,unsigned owner,uint64_t handle,const struct vm_udp_packet *p){struct vn_socket *s=vn_socket(n,owner,handle);if(!s)return -9;if(p->length>VM_UDP_MAX||!p->port)return -22;uint32_t dst=p->address;uint16_t dest_port=p->port;
 if(vm_dns_bridge_port && dst==VM_IPV4(10,0,2,3) && dest_port==53){
     dst=VM_IPV4(10,0,2,2);dest_port=(uint16_t)vm_dns_bridge_port;
 }
 uint8_t frame[VN_FRAME],mac[6];int r=vn_route(n,dst,mac);if(r)return r;vn_eth(n,frame,mac,0x800);vn_ip_header(n,frame+14,dst,17,8+p->length);uint8_t *udp=frame+34;vn_w16(udp,(uint16_t)s->port);vn_w16(udp+2,dest_port);vn_w16(udp+4,(uint16_t)(8+p->length));vn_w16(udp+6,0);vn_copy(udp+8,p->bytes,p->length);uint16_t sum=vn_checksum(vn_sum(vn_pseudo(n->info.address,dst,17,8+p->length),udp,8+p->length));vn_w16(udp+6,sum?sum:0xffff);r=vn_emit(n,frame,42+p->length);return r?r:p->length;}
static inline int vn_udp_recv(struct vn_net *n,unsigned owner,uint64_t handle,struct vm_udp_packet *p){struct vn_socket *s=vn_socket(n,owner,handle);if(!s)return -9;if(!s->count)return -11;*p=s->packets[s->head];s->head=(s->head+1)%VN_PACKETS;s->count--;return p->length;}
#include "tcp.h"
#include "dhcp.h"
static inline void vn_close_owner(struct vn_net *n,unsigned owner){vn_udp_close_owner(n,owner);vt_close_owner(n,owner);}
static inline int vn_receive(struct vn_net *n,const uint8_t *f,unsigned length){
 const uint8_t broadcast[6]={255,255,255,255,255,255};if(length<14||length>VN_FRAME||!vn_mac_valid(f+6)||(!vn_eq(f,n->info.mac,6)&&!vn_eq(f,broadcast,6)))goto drop;
 unsigned type=vn_u16(f+12);const uint8_t *ip=f+14;unsigned bytes=length-14;
 if(type==0x806){if(!n->info.address||bytes<28||vn_u16(ip)!=1||vn_u16(ip+2)!=0x800||ip[4]!=6||ip[5]!=4||!vn_eq(ip+8,f+6,6)||vn_u32(ip+24)!=n->info.address)goto drop;unsigned op=vn_u16(ip+6);uint32_t src=vn_u32(ip+14);if(!src||src==n->info.address)goto drop;
  if(op==2){if(!vn_eq(ip+18,n->info.mac,6))goto drop;struct vn_neighbor *a=vn_neighbor(n,src);if(!a||!a->pending)goto drop;vn_copy(a->mac,ip+8,6);a->valid=1;a->pending=0;}
  else if(op==1){struct vn_neighbor *a=vn_new_neighbor(n,src);vn_copy(a->mac,ip+8,6);a->valid=1;a->pending=0;vn_arp_emit(n,2,src,ip+8);}else goto drop;n->rx++;return 0;}
 if(type!=0x800||bytes<20||ip[0]!=0x45||!ip[8]||vn_checksum(vn_sum(0,ip,20))||(vn_u16(ip+6)&0xbfff))goto drop;
 unsigned total=vn_u16(ip+2);if(total<20||total>bytes)goto drop;uint32_t src=vn_u32(ip+12);if(!src||src==UINT32_MAX||(src>>28)==14)goto drop;const uint8_t *payload=ip+20;unsigned size=total-20;uint32_t dst=vn_u32(ip+16);
 if(ip[9]==17&&size>=8&&vn_u16(payload)==67&&vn_u16(payload+2)==68){if(vd_receive(n,src,dst,payload,size))goto drop;n->rx++;return 0;}
 if(!n->info.address||dst!=n->info.address)goto drop;
 if(ip[9]==17){if(size<8||vn_u16(payload+4)!=size||size-8>VM_UDP_MAX||!vn_u16(payload)||!vn_u16(payload+2))goto drop;if(vn_u16(payload+6)&&vn_checksum(vn_sum(vn_pseudo(src,n->info.address,17,size),payload,size)))goto drop;
  unsigned port=vn_u16(payload+2);for(unsigned i=0;i<VN_SOCKETS;i++){struct vn_socket *s=&n->sockets[i];if(s->owner&&s->port==port){if(s->count==VN_PACKETS)goto drop;struct vm_udp_packet *p=&s->packets[(s->head+s->count)%VN_PACKETS];*p=(struct vm_udp_packet){.address=src,.port=vn_u16(payload),.length=(uint16_t)(size-8)};if(vm_dns_bridge_port && src==VM_IPV4(10,0,2,2) && p->port==vm_dns_bridge_port){
      p->address=VM_IPV4(10,0,2,3);p->port=53;
  }
  vn_copy(p->bytes,payload+8,p->length);s->count++;n->rx++;return 0;}}goto drop;}
 if(ip[9]==6){int r=vt_receive(n,src,payload,size);if(r)goto drop;n->rx++;return 0;}
 if(ip[9]==1){if(size<8||payload[0]!=8||payload[1]||vn_checksum(vn_sum(0,payload,size)))goto drop;uint8_t reply[VN_FRAME];vn_eth(n,reply,f+6,0x800);vn_ip_header(n,reply+14,src,1,size);vn_copy(reply+34,payload,size);reply[34]=0;vn_w16(reply+36,0);vn_w16(reply+36,vn_checksum(vn_sum(0,reply+34,size)));n->rx++;return vn_emit(n,reply,34+size);}
 drop:n->dropped++;return -22;
}
#endif
