#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "net.h"
struct wire {unsigned n,count;uint8_t bytes[VN_FRAME];};
static int send(void *ctx,const uint8_t *f,unsigned n){struct wire *w=ctx;assert(n>=60&&n<=VN_FRAME);memcpy(w->bytes,f,n);w->n=n;w->count++;return 0;}
static uint32_t rand32(uint32_t *s){*s^=*s<<13;*s^=*s>>17;*s^=*s<<5;return *s;}
int main(void){
 struct vn_net a,b;struct wire wa={0},wb={0};uint8_t ma[]={2,0,0,0,0,1},mb[]={2,0,0,0,0,2};uint32_t ia=VM_IPV4(10,0,2,15),ib=VM_IPV4(10,0,2,2),mask=VM_IPV4(255,255,255,0);vn_init(&a,ma,ia,mask,ib,send,&wa);vn_init(&b,mb,ib,mask,ia,send,&wb);
 int64_t ha=vn_bind(&a,4,12345),hb=vn_bind(&b,5,54321);assert(ha>0&&hb>0&&vn_bind(&a,8,12345)==-98&&vn_bind(&a,4,80)==-22);struct vm_udp_packet p={.address=ib,.port=54321,.length=5,.bytes="hello"},got;
 assert(vn_udp_send(&a,3,ha,&p)==-9&&vn_udp_send(&a,4,ha,&p)==-11&&vn_u16(wa.bytes+12)==0x806);
 assert(!vn_receive(&b,wa.bytes,wa.n)&&vn_u16(wb.bytes+20)==2&&!vn_receive(&a,wb.bytes,wb.n));assert(vn_udp_send(&a,4,ha,&p)==5&&vn_u16(wa.bytes+12)==0x800);
 assert(!vn_receive(&b,wa.bytes,wa.n)&&vn_udp_recv(&b,5,hb,&got)==5&&got.address==ia&&got.port==12345&&!memcmp(got.bytes,"hello",5));assert(vn_udp_recv(&b,5,hb,&got)==-11);
 wa.bytes[42]^=1;assert(vn_receive(&b,wa.bytes,wa.n)==-22);wa.bytes[42]^=1;for(unsigned i=0;i<VN_PACKETS;i++)assert(!vn_receive(&b,wa.bytes,wa.n));assert(vn_receive(&b,wa.bytes,wa.n)==-22);for(unsigned i=0;i<VN_PACKETS;i++)assert(vn_udp_recv(&b,5,hb,&got)==5);assert(vn_udp_recv(&b,5,hb,&got)==-11);
 /* ICMP echo request with an odd-length payload. */
 uint8_t f[VN_FRAME]={0};vn_eth(&a,f,mb,0x800);vn_ip_header(&a,f+14,ib,1,13);f[34]=8;f[38]=1;memcpy(f+42,"hello",5);vn_w16(f+36,vn_checksum(vn_sum(0,f+34,13)));assert(!vn_receive(&b,f,60)&&wb.bytes[34]==0&&!vn_checksum(vn_sum(0,wb.bytes+34,13)));
 /* Invalid length/checksum and fragment rejection. */
 vn_w16(f+20,0x2000);vn_w16(f+24,0);vn_w16(f+24,vn_checksum(vn_sum(0,f+14,20)));assert(vn_receive(&b,f,60)==-22);for(unsigned n=0;n<42;n++)assert(vn_receive(&b,f,n)==-22);
 assert(!vn_close(&a,4,ha));int64_t new=vn_bind(&a,4,12345);assert(new>0&&new!=ha&&vn_udp_send(&a,4,ha,&p)==-9);vn_close_owner(&a,4);assert(vn_udp_send(&a,4,new,&p)==-9);
 uint32_t seed=0x5bad1234;for(unsigned k=0;k<20000;k++){unsigned n=rand32(&seed)%VN_FRAME;for(unsigned i=0;i<n;i++)f[i]=(uint8_t)rand32(&seed);if(n>=14){memcpy(f,mb,6);memcpy(f+6,ma,6);vn_w16(f+12,k&1?0x800:0x806);}vn_receive(&b,f,n);}
 puts("[NET] PASS ARP request/reply, IPv4/UDP checksums, ICMP, queue limits, ownership, stale handles and 20000 malformed frames");return 0;
}
