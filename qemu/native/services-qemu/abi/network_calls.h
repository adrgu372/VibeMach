#ifndef VIBE_NET_CALLS_H
#define VIBE_NET_CALLS_H
#include <stdint.h>
/* Native IPv4 UDP API. Integers are host order, IPv4 numeric address is
 * written as a.b.c.d = (a<<24)|(b<<16)|(c<<8)|d. Handles are not FDs. */
#define VM_UDP_MAX 1200u
#define VM_TCP_IO_MAX 1200u
enum vm_tcp_call { VM_SYS_TCP_CONNECT=125, VM_SYS_TCP_STATUS=126, VM_SYS_TCP_WRITE=127, VM_SYS_TCP_READ=128, VM_SYS_TCP_CLOSE=129, VM_SYS_TCP_LISTEN=134, VM_SYS_TCP_ACCEPT=135, VM_SYS_TCP_DRAIN=136 };
enum vm_dhcp_call {VM_SYS_DHCP_START=130,VM_SYS_DHCP_INFO=131,VM_SYS_DHCP_STATIC=132,VM_SYS_NET_STATS=133};
enum vm_dhcp_state {VM_DHCP_IDLE,VM_DHCP_DISCOVER,VM_DHCP_REQUEST,VM_DHCP_BOUND,VM_DHCP_FAILED,VM_DHCP_EXPIRED};
enum vm_net_mode {VM_NET_NONE,VM_NET_STATIC,VM_NET_DHCP};
struct vm_dhcp_info {uint32_t state,mode,server,dns,lease_seconds,attempts;int32_t error;};
struct vm_net_stats {uint32_t rx,tx,dropped,udp_open,tcp_open,tcp_connecting,tcp_closing,tcp_error;};
#define VM_IPV4(a,b,c,d) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(uint32_t)(d))
struct vm_net_info {uint32_t address,netmask,gateway;uint8_t mac[6];uint16_t reserved;};
struct vm_udp_packet {uint32_t address;uint16_t port,length;uint8_t bytes[VM_UDP_MAX];};
#endif
