#include <assert.h>
#include <stdio.h>
#include "dhcp-wire.h"
static void reply(uint8_t *f,const uint8_t *mac,uint32_t xid,unsigned type){
    dhcp_build(f,mac,xid,1,0,0);
    uint8_t *h=f+14,*u=h+20,*b=u+8;
    memcpy(f,mac,6);put32(h+12,0xc0a80101);put16(h+10,0);put16(h+10,~sum16(h,20));
    put16(u,67);put16(u+2,68);b[0]=2;put32(b+16,0xc0a80164);
    memset(b+240,0,60);uint8_t opt[]={53,1,0,54,4,192,168,1,1,1,4,255,255,255,0,3,4,192,168,1,1,51,4,0,0,14,16,255};
    opt[2]=(uint8_t)type;memcpy(b+240,opt,sizeof(opt));
}
int main(void){
    uint8_t f[DHCP_FRAME],mac[]={2,1,2,3,4,5};const uint32_t xid=0x12345678;
    struct dhcp_reply r;
    dhcp_build(f,mac,xid,1,0,0);assert(be16(f+12)==0x800&&sum16(f+14,20)==65535&&be16(f+34)==68&&be16(f+36)==67&&f[42]==1&&f[284]==1);
    dhcp_build(f,mac,xid,3,0xc0a80164,0xc0a80101);assert(f[284]==3);
    for(unsigned type=2;type<=6;type+=3){reply(f,mac,xid,type);assert(!dhcp_parse(f,sizeof(f),mac,xid,&r));assert(r.type==type&&r.ip==0xc0a80164&&r.server==0xc0a80101&&r.mask==0xffffff00&&r.router==r.server&&r.lease==3600);}
    reply(f,mac,xid,6);assert(!dhcp_parse(f,sizeof(f),mac,xid,&r)&&r.type==6);
    reply(f,mac,xid,2);for(unsigned n=0;n<sizeof(f);n++)assert(dhcp_parse(f,n,mac,xid,&r));
    assert(dhcp_parse(f,sizeof(f),mac,xid+1,&r));f[70]^=1;assert(dhcp_parse(f,sizeof(f),mac,xid,&r));
    reply(f,mac,xid,2);put16(f+38,65535);assert(dhcp_parse(f,sizeof(f),mac,xid,&r));
    reply(f,mac,xid,2);f[283]=255;assert(dhcp_parse(f,sizeof(f),mac,xid,&r));
    reply(f,mac,xid,2);f[24]^=1;assert(dhcp_parse(f,sizeof(f),mac,xid,&r));
    puts("[DHCP] PASS request encoding, offer/ACK/NAK decoding, truncated packet and malformed fields");
}
