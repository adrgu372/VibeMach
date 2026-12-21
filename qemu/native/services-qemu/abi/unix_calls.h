#ifndef VIBE_UNIX_CALLS_H
#define VIBE_UNIX_CALLS_H
#include <stdint.h>
enum vm_unix_op {
 VM_SIGACT=157,VM_SIGMASK=158,VM_SIGPENDING=159,VM_SIGRETURN=160,
 VM_SIGSUSPEND=161,VM_SIGWAIT=162,VM_SIGSTACK=163,VM_GROUP=164,
 VM_TTYGROUP=165,VM_ITIMER=166,VM_CONSOLE_ATTR=167,VM_CONSOLE_READ=168,VM_SIGPOLL=169
};
struct vx_action {uint64_t handler,flags,restorer,mask;};
struct vx_stack {uint64_t addr,flags,size;};
struct vx_info {int signo,error,code,pad;uint32_t pid,uid;uint64_t value;uint8_t rest[96];};
struct vx_tty {uint32_t iflag,oflag,cflag,lflag;uint8_t line,cc[19];};
struct vx_poll {uint64_t mask,sec,nsec;};
struct vx_interval {int64_t period_s,period_us,at_s,at_us;};
#endif
