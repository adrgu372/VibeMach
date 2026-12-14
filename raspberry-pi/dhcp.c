/* Minimal DHCP lease probe over the real CYW43 Ethernet transport.
 * No TCP/IP stack or lease renewal in the diagnostic image. */
#include "dhcp-wire.h"
#include "dhcp.h"
#include "net.h"
#include "hal/hal.h"
#include "cyw43.h"
#include "printf.h"
static uint32_t lease_ip,lease_deadline;
void dhcp_clear(void){lease_ip=0;lease_deadline=0;net_set_config(0,0,0,0);}
/* No renewal yet: clear expired lease rather than use a stale address. */
void dhcp_tick(void){if(lease_ip&&(int32_t)(hal_get_time_us()-lease_deadline)>=0)dhcp_clear();}
static void ip_print(uint32_t a){printf("%u.%u.%u.%u",a>>24,(a>>16)&255u,(a>>8)&255u,a&255u);}
int dhcp_run(uint32_t timeout_ms){uint8_t mac[6],tx[DHCP_FRAME],rx[1514];uint32_t start=hal_get_time_us(),xid=start^0x56494245u,send_at=start;struct dhcp_reply offer={0},r;int requested=0;dhcp_clear();cyw43_net_driver.get_mac(mac);if(timeout_ms>20000)timeout_ms=20000;while((uint32_t)(hal_get_time_us()-start)<timeout_ms*1000u){uint32_t now=hal_get_time_us();if((int32_t)(now-send_at)>=0){dhcp_build(tx,mac,xid,requested?3:1,offer.ip,offer.server);if(cyw43_net_driver.send(tx,sizeof(tx))<0)printf("[DHCP] send failed\n");send_at=now+1000000u;}for(unsigned j=0;j<16&&cyw43_net_driver.has_packet();j++){int n=cyw43_net_driver.recv(rx,sizeof(rx));if(n<=0||(unsigned)n>sizeof(rx)||dhcp_parse(rx,(unsigned)n,mac,xid,&r))continue;if(!requested&&r.type==2){offer=r;requested=1;send_at=hal_get_time_us();break;}if(requested&&r.server==offer.server&&r.type==6){printf("[DHCP] NAK\n");return -1;}if(requested&&r.type==5&&r.ip==offer.ip&&r.server==offer.server){lease_ip=r.ip;unsigned ttl=r.lease?r.lease:60; if(ttl>1800)ttl=1800;lease_deadline=hal_get_time_us()+ttl*1000000u;net_set_config(r.ip,r.mask?r.mask:0xffffff00u,r.router,0);printf("[DHCP] ACK IPv4 ");ip_print(r.ip);printf(" gateway ");ip_print(r.router);printf(" lease %u s\n",r.lease);return 0;}}sleep_ms(10);}printf("[DHCP] timeout; association may exist without IP\n");return -1;}
