/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_EVENT_CALLS_H
#define VM_EVENT_CALLS_H
#include <stdint.h>
enum vm_event_call {
    VM_SYS_EVENTFD=196, VM_SYS_TIMERFD=197,
    VM_SYS_TIMERFD_SET=198, VM_SYS_TIMERFD_GET=199
};
#define VM_EVENT_SEMAPHORE 1u
#define VM_TIMER_ABSTIME 1u
struct vm_timer_spec { uint64_t interval_sec,interval_ns,value_sec,value_ns; };
_Static_assert(sizeof(struct vm_timer_spec)==32,"timer ABI");
#endif
