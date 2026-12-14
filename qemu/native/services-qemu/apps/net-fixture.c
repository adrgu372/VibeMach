#include "vibe/libc.h"
static void check(int ok,unsigned step){if(!ok){vibe_printf("[NET] FAIL step %u errno %d\n",step,vibe_errno);vibe_exit(1);}}
int main(int argc,char **argv,char **envp){(void)envp;check(argc==2,1);unsigned port=0;for(char *s=argv[1];*s;s++){check(*s>='0'&&*s<='9'&&port<6554,2);port=port*10+(unsigned)(*s-'0');}check(port>1023&&port<=65535,3);
 struct vm_net_info info;check(!vibe_net_info(&info)&&info.address==VM_IPV4(10,0,2,15)&&info.gateway==VM_IPV4(10,0,2,2),4);long h=vibe_udp_bind(0);check(h>0,5);
 const unsigned lengths[]={17,1200,1};for(unsigned k=0;k<3;k++){
  struct vm_udp_packet p={.address=info.gateway,.port=(uint16_t)port,.length=(uint16_t)lengths[k]},r;for(unsigned i=0;i<p.length;i++)p.bytes[i]=(uint8_t)(i*13+k);
  long sent=-1;for(unsigned tries=0;tries<300;tries++){sent=vibe_udp_send(h,&p);if(sent>=0)break;check(vibe_errno==11,6);vibe_nanosleep(10000000);}check(sent==p.length,7);
  long got=-1;for(unsigned tries=0;tries<300;tries++){got=vibe_udp_recv(h,&r);if(got>=0)break;check(vibe_errno==11,8);vibe_nanosleep(10000000);}check(got==p.length&&r.address==info.gateway&&r.port==port&&r.length==p.length&&!memcmp(p.bytes,r.bytes,p.length),9);
 }
 check(!vibe_udp_close(h)&&vibe_udp_recv(h,(struct vm_udp_packet*)0x80000000)==-1,10);vibe_printf("[NET] PASS native VirtIO Net UDP loopback through host echo (3 datagrams)\n");return 0;
}
