/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_LOCAL_CALLS_H
#define VM_LOCAL_CALLS_H
#include <stdint.h>
enum vm_local_call {VM_SYS_LOCAL_CREATE=200,VM_SYS_LOCAL_BIND=201,VM_SYS_LOCAL_LISTEN=202,
    VM_SYS_LOCAL_CONNECT=203,VM_SYS_LOCAL_ACCEPT=204,VM_SYS_LOCAL_NAME=205};
#define VM_LOCAL_NAME_MAX 108u
struct vm_local_addr {uint32_t length,reserved;uint8_t name[VM_LOCAL_NAME_MAX];uint8_t padding[4];};
_Static_assert(sizeof(struct vm_local_addr)==120,"local address wire");
/* Snapshot at socketpair or connect/listen: identity of the peer at
 * connection creation, not the current holder of a transferred descriptor. */
#define VM_SYS_LOCAL_PEERCRED 210u
struct vm_peercred {int32_t pid;uint32_t uid,gid;};
_Static_assert(sizeof(struct vm_peercred)==12,"SO_PEERCRED wire layout");
#endif
