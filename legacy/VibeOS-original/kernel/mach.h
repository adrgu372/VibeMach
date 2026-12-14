#ifndef VIBE_MACH_H
#define VIBE_MACH_H
#include <stdint.h>
void mach_init(void);
int mach_experimental(void);
void mach_reap(uint32_t pid);
uint32_t mach_port_create(void);
int mach_port_send(uint32_t port,const void *data,unsigned len);
int mach_port_recv(uint32_t port,void *data,unsigned cap,uint32_t *sender);
int mach_port_close(uint32_t port);
int mach_preempt_enable(int enabled);
uint32_t mach_preempt_count(void);
int mach_port_pending(uint32_t owner,uint32_t port);
int mach_port_recv_wait(uint32_t port,void *data,unsigned cap,uint32_t *sender,unsigned timeout_ticks);
#endif
