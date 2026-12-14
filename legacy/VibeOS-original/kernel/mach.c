#include "mach.h"
#include "mach_ports.h"
#include "process.h"
#include "vfs.h"
#include "printf.h"
#include "hal/hal.h"
static mk_table ports;
static int experimental;
static uint64_t irq_lock(void) { uint64_t s; asm volatile("mrs %0, daif\nmsr daifset, #2" : "=r"(s) :: "memory"); return s; }
static void irq_unlock(uint64_t s) { asm volatile("msr daif, %0" :: "r"(s) : "memory"); }
static uint32_t caller(void) { process_t *p=process_current(); return p&&p->pid>0?(uint32_t)p->pid:0; }
void mach_init(void) {
    vfs_node_t *n=vfs_lookup("/etc/mach_probe");
    experimental=n&&vfs_is_file(n);
    printf("[MACH] %s\n",experimental?"Experimental opt-in preemption, 20ms at 100Hz; legacy apps cooperative":"Legacy scheduler; experimental mode disabled");
}
int mach_experimental(void) { return experimental; }
void mach_reap(uint32_t pid) { uint64_t s=irq_lock(); mk_reap(&ports,pid); irq_unlock(s); }
uint32_t mach_port_create(void) { uint64_t s=irq_lock(); uint32_t r=experimental?mk_create(&ports,caller()):0; irq_unlock(s); return r; }
int mach_port_send(uint32_t p,const void *d,unsigned n) { uint64_t s=irq_lock(); int r=experimental?mk_send(&ports,caller(),p,d,n):-1; irq_unlock(s); return r; }
int mach_port_recv(uint32_t p,void *d,unsigned n,uint32_t *from) { uint64_t s=irq_lock(); int r=experimental?mk_recv(&ports,caller(),p,d,n,from):-1; irq_unlock(s); return r; }
int mach_port_close(uint32_t p) { uint64_t s=irq_lock(); int r=experimental?mk_close(&ports,caller(),p):-1; irq_unlock(s); return r; }
/* IRQ or scheduler calls with IRQ already masked; single-core only. */
int mach_port_pending(uint32_t owner,uint32_t port) {
    mk_port *p=mk_find(&ports,port);
    return !p || p->owner!=owner ? -1 : (p->count!=0);
}
int mach_port_recv_wait(uint32_t port,void *data,unsigned cap,uint32_t *sender,unsigned timeout_ticks) {
    if(timeout_ticks>6000)return -1;
    uint64_t deadline=hal_timer_get_ticks()+timeout_ticks;
    for(;;) {
        int rc=mach_port_recv(port,data,cap,sender);
        if(rc!=-2 || !timeout_ticks)return rc;
        if(hal_timer_get_ticks()>=deadline)return -4;
        if(mach_wait_port(port,deadline)<0)return -1;
    }
}
