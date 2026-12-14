#ifndef VIBE_NET_CALLS_H
#define VIBE_NET_CALLS_H
#include <stdint.h>
/* Native IPv4 UDP API. Integers are host order, IPv4 numeric address is
 * written as a.b.c.d = (a<<24)|(b<<16)|(c<<8)|d. Handles are not FDs. */
#define VM_UDP_MAX 1200u
#define VM_IPV4(a,b,c,d) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(uint32_t)(d))
struct vm_net_info {uint32_t address,netmask,gateway;uint8_t mac[6];uint16_t reserved;};
struct vm_udp_packet {uint32_t address;uint16_t port,length;uint8_t bytes[VM_UDP_MAX];};
#endif
