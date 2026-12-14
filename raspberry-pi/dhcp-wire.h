#ifndef PI_DHCP_WIRE_H
#define PI_DHCP_WIRE_H
#include <stdint.h>
#include <stddef.h>
#include "string.h"
static inline unsigned be16(const uint8_t *p){return ((unsigned)p[0]<<8)|p[1];}
static inline uint32_t be32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static inline void put16(uint8_t *p,unsigned n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
static inline void put32(uint8_t *p,uint32_t n){p[0]=(uint8_t)(n>>24);p[1]=(uint8_t)(n>>16);p[2]=(uint8_t)(n>>8);p[3]=(uint8_t)n;}
static inline unsigned sum16(const uint8_t *p,unsigned n){uint32_t s=0;while(n>=2){s+=be16(p);p+=2;n-=2;}if(n)s+=(unsigned)p[0]<<8;while(s>>16)s=(s&65535)+(s>>16);return (unsigned)s;}
struct dhcp_reply {uint32_t ip,server,mask,router,lease;unsigned type;};
/* DHCP discover/request are IPv4 broadcasts with BOOTP minimum padding.
 * UDP checksum zero is permitted for IPv4. All fields are network order. */
#define DHCP_FRAME 342u
static inline void dhcp_build(uint8_t f[DHCP_FRAME],const uint8_t mac[6],uint32_t xid,unsigned type,uint32_t ip,uint32_t server){memset(f,0,DHCP_FRAME);memset(f,255,6);memcpy(f+6,mac,6);put16(f+12,0x0800);uint8_t *h=f+14,*u=h+20,*b=u+8;h[0]=0x45;put16(h+2,DHCP_FRAME-14);h[8]=64;h[9]=17;put32(h+16,0xffffffff);put16(h+10,(~sum16(h,20))&65535);put16(u,68);put16(u+2,67);put16(u+4,DHCP_FRAME-34);b[0]=1;b[1]=1;b[2]=6;put32(b+4,xid);b[10]=0x80;memcpy(b+28,mac,6);put32(b+236,0x63825363);unsigned p=240;b[p++]=53;b[p++]=1;b[p++]=(uint8_t)type;b[p++]=61;b[p++]=7;b[p++]=1;memcpy(b+p,mac,6);p+=6;if(type==3){b[p++]=50;b[p++]=4;put32(b+p,ip);p+=4;b[p++]=54;b[p++]=4;put32(b+p,server);p+=4;}b[p++]=55;b[p++]=3;b[p++]=1;b[p++]=3;b[p++]=51;b[p]=255;}
static inline int dhcp_parse(const uint8_t *f,unsigned n,const uint8_t mac[6],uint32_t xid,struct dhcp_reply *out){
 if(n<14+20+8+244||be16(f+12)!=0x0800)return -1;static const uint8_t bc[6]={255,255,255,255,255,255};if(memcmp(f,mac,6)&&memcmp(f,bc,6))return -1;const uint8_t *h=f+14;if((h[0]>>4)!=4||h[9]!=17)return -1;unsigned ih=(h[0]&15u)*4,total=be16(h+2);if(ih<20||ih>60||total>n-14||total<ih+8+244||sum16(h,ih)!=65535||(be16(h+6)&0x3fff))return -1;const uint8_t *u=h+ih;unsigned un=be16(u+4);if(be16(u)!=67||be16(u+2)!=68||un<8+244||un>total-ih)return -1;
 if(be16(u+6)){uint32_t s=sum16(h+12,8)+17+un+sum16(u,un);while(s>>16)s=(s&65535)+(s>>16);if(s!=65535)return -1;}
 const uint8_t *b=u+8;unsigned bn=un-8;if(b[0]!=2||b[1]!=1||b[2]!=6||be32(b+4)!=xid||memcmp(b+28,mac,6)||be32(b+236)!=0x63825363)return -1;struct dhcp_reply r={.ip=be32(b+16)};int end=0;for(unsigned i=240;i<bn;){unsigned t=b[i++];if(t==255){end=1;break;}if(!t)continue;if(i>=bn)return -1;unsigned l=b[i++];if(l>bn-i)return -1;switch(t){case 53:if(l!=1||r.type)return -1;r.type=b[i];break;case 54:if(l!=4)return -1;r.server=be32(b+i);break;case 1:if(l==4)r.mask=be32(b+i);break;case 3:if(l>=4)r.router=be32(b+i);break;case 51:if(l==4)r.lease=be32(b+i);break;}i+=l;}
 if(!end||!r.server||(r.type!=2&&r.type!=5&&r.type!=6)||(r.type!=6&&(!r.ip||r.ip==0xffffffffu)))return -1;*out=r;return 0;
}
#endif
