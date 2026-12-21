#ifndef VIBEMACH_FUTEX_ABI_H
#define VIBEMACH_FUTEX_ABI_H

#include <stdint.h>
/* Scheduler ticks are 10 ms; UINT64_MAX denotes no deadline. */
#define VM_FUTEX_FOREVER UINT64_MAX
#define VM_FUTEX_TICK_NS UINT64_C(10000000)

enum vm_futex_call { VM_SYS_FUTEX_WAIT = 74, VM_SYS_FUTEX_WAKE = 75, VM_SYS_FUTEX_REQUEUE_PRIVATE = 207 };

/* REQUEUE_PRIVATE: x0=source VA, x1=destination VA, x2=
 * (uint64_t)nr_requeue << 32 | nr_wake. Return woken + moved. */

#endif
