/* SPDX-License-Identifier: GPL-3.0-only */
/* Bounded DHCPv4 acquisition (DISCOVER/OFFER/REQUEST/ACK), on demand.
 * No automatic renewal, relay, option overload, or conflict probing.
 * Static QEMU NAT defaults are retained until a valid ACK is committed. */
#ifndef VIBE_DHCP_H
#define VIBE_DHCP_H
#define VD_MAGIC 0x63825363u
#define VD_TIMEOUT 1500u
#define VD_DISCOVER 1u
#define VD_OFFER 2u
#define VD_REQUEST 3u
#define VD_ACK 5u
#define VD_NAK 6u
struct vd_options {uint32_t server,mask,router,dns,lease;unsigned type,seen;};
static inline unsigned vd_pending(const struct vn_net *n){return n->dhcp.state==VM_DHCP_DISCOVER||n->dhcp.state==VM_DHCP_REQUEST;}
static inline int vd_busy(const struct vn_net *n){for(unsigned i=0;i<VN_TCP_LISTENERS;i++)if(n->listeners[i].owner)return 1;for(unsigned i=0;i<VN_SOCKETS;i++)if(n->sockets[i].owner)return 1;for(unsigned i=0;i<VN_TCP_SOCKETS;i++)if(n->tcp[i].state)return 1;return 0;}
static inline int vd_unicast(uint32_t a){return a&&a!=UINT32_MAX&&(a>>24)!=0&&(a>>24)!=127&&(a>>28)<14;}
static inline int vd_mask(uint32_t m){uint32_t inv=~m;return m&&inv>=3&&!(inv&(inv+1u));}
static inline int vd_host(uint32_t ip,uint32_t mask){return vd_unicast(ip)&&vd_mask(mask)&&(ip&~mask)&&(ip&~mask)!=~mask;}
static inline void vd_flush_arp(struct vn_net *n){for(unsigned i=0;i<VN_ARP;i++)n->arp[i]=(struct vn_neighbor){0};n->arp_next=0;}
static inline void vd_expire(struct vn_net *n){n->dhcp.bound=0;n->dhcp.dns=n->dhcp.server=0;n->dhcp.lease_until=0;n->info.address=n->info.netmask=n->info.gateway=0;vd_flush_arp(n);for(unsigned i=0;i<VN_SOCKETS;i++){struct vn_socket *s=&n->sockets[i];s->owner=s->port=s->head=s->count=0;}for(unsigned i=0;i<VN_TCP_SOCKETS;i++)vt_reset(&n->tcp[i]);for(unsigned i=0;i<VN_TCP_LISTENERS;i++)n->listeners[i].owner=n->listeners[i].port=0;n->iss_count=0;if(!vd_pending(n))n->dhcp.state=VM_DHCP_EXPIRED;}
static inline void vd_failed(struct vn_net *n,int error){n->dhcp.state=VM_DHCP_FAILED;n->dhcp.error=error;}
static inline int vd_start(struct vn_net *n,uint32_t xid,uint64_t tick){if(!n->send)return -19;if(vd_pending(n)||vd_busy(n))return -16;n->dhcp.xid=xid;n->dhcp.offer=n->dhcp.offer_server=0;n->dhcp.state=VM_DHCP_DISCOVER;n->dhcp.error=0;n->dhcp.attempts=0;n->dhcp.retry_at=tick;n->dhcp.deadline=tick+VD_TIMEOUT;return 0;}
static inline int vd_static(struct vn_net *n){if(!n->send)return -19;if(vd_busy(n))return -16;n->dhcp=(struct vn_dhcp){0};n->info=n->static_info;vd_flush_arp(n);return 0;}
static inline void vd_info(struct vn_net *n,uint64_t tick,struct vm_dhcp_info *out){*out=(struct vm_dhcp_info){.state=n->dhcp.state,.mode=n->dhcp.bound?VM_NET_DHCP:n->info.address?VM_NET_STATIC:VM_NET_NONE,.server=n->dhcp.server,.dns=n->dhcp.bound?n->dhcp.dns:n->info.address?VM_IPV4(10,0,2,3):0,.lease_seconds=n->dhcp.bound&&tick<n->dhcp.lease_until?(uint32_t)((n->dhcp.lease_until-tick+99)/100):0,.attempts=n->dhcp.attempts,.error=n->dhcp.error};}
static inline unsigned vd_opt(uint8_t *b,unsigned at,unsigned tag,uint32_t val){b[at++]=(uint8_t)tag;b[at++]=4;vn_w32(b+at,val);return at+4;}
static inline int vd_emit(struct vn_net *n){uint8_t f[14+20+8+300]={0};const uint8_t broadcast[6]={255,255,255,255,255,255};vn_eth(n,f,broadcast,0x800);vn_ip_header(n,f+14,UINT32_MAX,17,308);vn_w32(f+26,0);vn_w16(f+24,0);vn_w16(f+24,vn_checksum(vn_sum(0,f+14,20)));uint8_t *u=f+34,*b=u+8;vn_w16(u,68);vn_w16(u+2,67);vn_w16(u+4,308);b[0]=1;b[1]=1;b[2]=6;vn_w32(b+4,n->dhcp.xid);vn_w16(b+10,0x8000);vn_copy(b+28,n->info.mac,6);vn_w32(b+236,VD_MAGIC);unsigned at=240;b[at++]=53;b[at++]=1;b[at++]=(uint8_t)(n->dhcp.state==VM_DHCP_DISCOVER?VD_DISCOVER:VD_REQUEST);b[at++]=61;b[at++]=7;b[at++]=1;vn_copy(b+at,n->info.mac,6);at+=6;if(n->dhcp.state==VM_DHCP_REQUEST){at=vd_opt(b,at,50,n->dhcp.offer);at=vd_opt(b,at,54,n->dhcp.offer_server);}b[at++]=55;b[at++]=4;b[at++]=1;b[at++]=3;b[at++]=6;b[at++]=51;b[at++]=255;uint16_t sum=vn_checksum(vn_sum(vn_pseudo(0,UINT32_MAX,17,308),u,308));vn_w16(u+6,sum?sum:0xffff);return vn_emit(n,f,sizeof(f));}
static inline void vd_poll(struct vn_net *n,uint64_t tick){if(n->dhcp.bound&&tick>=n->dhcp.lease_until)vd_expire(n);if(!vd_pending(n))return;if(tick>=n->dhcp.deadline){vd_failed(n,-110);return;}if(tick<n->dhcp.retry_at)return;int rc=vd_emit(n);if(!rc){unsigned shift=n->dhcp.attempts<2?n->dhcp.attempts:2;n->dhcp.attempts++;n->dhcp.retry_at=tick+(100u<<shift);}else if(rc==-11)n->dhcp.retry_at=tick+10;else vd_failed(n,rc);}
static inline int vd_parse(const uint8_t *b,unsigned len,struct vd_options *o){if(len<241||vn_u32(b+236)!=VD_MAGIC)return -22;*o=(struct vd_options){0};for(unsigned at=240;at<len;){unsigned tag=b[at++];if(!tag)continue;if(tag==255)return o->type&&o->server?0:-22;if(at>=len)return -22;unsigned n=b[at++];if(n>len-at)return -22;unsigned bit=0;switch(tag){case 53:bit=1;if(n!=1)return -22;o->type=b[at];break;case 54:bit=2;if(n!=4)return -22;o->server=vn_u32(b+at);break;case 1:bit=4;if(n!=4)return -22;o->mask=vn_u32(b+at);break;case 3:bit=8;if(!n||n%4)return -22;o->router=vn_u32(b+at);break;case 6:bit=16;if(!n||n%4)return -22;o->dns=vn_u32(b+at);break;case 51:bit=32;if(n!=4)return -22;o->lease=vn_u32(b+at);break;case 52:/* No option overload support. */return -95;default:break;}if(bit&o->seen)return -22;o->seen|=bit;at+=n;}return -22;}
static inline int vd_receive(struct vn_net *n,uint32_t src,uint32_t dst,const uint8_t *u,unsigned size){if(!vd_pending(n)||!n->dhcp.attempts||size<8+241||vn_u16(u)!=67||vn_u16(u+2)!=68||vn_u16(u+4)!=size)return -22;if(vn_u16(u+6)&&vn_checksum(vn_sum(vn_pseudo(src,dst,17,size),u,size)))return -22;const uint8_t *b=u+8;uint32_t yi=vn_u32(b+16);if(b[0]!=2||b[1]!=1||b[2]!=6||vn_u32(b+4)!=n->dhcp.xid||!vn_eq(b+28,n->info.mac,6)||(dst!=UINT32_MAX&&dst!=n->info.address&&(!yi||dst!=yi)))return -22;struct vd_options o;int rc=vd_parse(b,size-8,&o);if(rc||!vd_unicast(o.server)||src!=o.server)return -22;
 if(n->dhcp.state==VM_DHCP_DISCOVER){if(o.type!=VD_OFFER||!vd_unicast(yi))return -22;n->dhcp.offer=yi;n->dhcp.offer_server=o.server;n->dhcp.state=VM_DHCP_REQUEST;n->dhcp.attempts=0;n->dhcp.retry_at=n->tcp_now;return 0;}
 if(o.server!=n->dhcp.offer_server)return -22;if(o.type==VD_NAK){/* A rejected old lease cannot continue. */if(n->dhcp.bound)vd_expire(n);vd_failed(n,-111);return 0;}if(o.type!=VD_ACK||yi!=n->dhcp.offer||!vd_host(yi,o.mask)||!vd_host(o.router,o.mask)||o.router==yi||(o.router&o.mask)!=(yi&o.mask)||!vd_unicast(o.dns)||!o.lease)return -22;
 n->info.address=yi;n->info.netmask=o.mask;n->info.gateway=o.router;vd_flush_arp(n);n->dhcp.bound=1;n->dhcp.server=o.server;n->dhcp.dns=o.dns;n->dhcp.lease_until=n->tcp_now+(uint64_t)o.lease*100;n->dhcp.state=VM_DHCP_BOUND;n->dhcp.error=0;return 0;}
#endif
