/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_THREAD_CALLS_H
#define VM_THREAD_CALLS_H
#include <stdint.h>
enum vm_thread_call {
    VM_SYS_THREAD_CLONE=187,VM_SYS_THREAD_GETTID=188,VM_SYS_THREAD_SETTID=189,
    VM_SYS_THREAD_EXIT=190,VM_SYS_THREAD_EXIT_GROUP=191,VM_SYS_THREAD_SIGNAL=192,
    VM_SYS_THREAD_YIELD=193,VM_SYS_FUTEX_WAIT_LOCAL=194,VM_SYS_FUTEX_WAKE_LOCAL=195
};
/* Exactly the musl 1.2.5 AArch64 pthread clone profile. No generic clone. */
#define VM_THREAD_CLONE_FLAGS UINT64_C(0x7d0f00)
#define VM_TID_BASE 65536u
struct vm_thread_launch {
    uint64_t entry,stack,flags,arg,ptid,tls,ctid,return_pc;
};
_Static_assert(sizeof(struct vm_thread_launch)==64,"thread launch ABI");
#endif
