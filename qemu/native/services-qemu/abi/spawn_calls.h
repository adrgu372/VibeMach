/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_SPAWN_CALLS_H
#define VM_SPAWN_CALLS_H
#include <stdint.h>
#include "posix_calls.h"
/* x0=path, x1=struct vm_launch*, x2=struct vm_spawn_fds*.
 * Starts a fresh address space, returns POSIX PID (or negative errno).
 * Only listed descriptors reach the child. Never forks a live pthread VM. */
#define VM_SYS_SPAWN_EXPLICIT 208u
#define VM_SPAWN_NEW_GROUP 1u
#define VM_SPAWN_DIE_WITH_PARENT 2u
#define VM_SPAWN_FLAGS (VM_SPAWN_NEW_GROUP|VM_SPAWN_DIE_WITH_PARENT)
struct vibe_spawn_fd { int32_t source,destination; };
struct vm_spawn_fds { uint32_t count,flags;struct vibe_spawn_fd map[VM_FD_MAX]; };
_Static_assert(sizeof(struct vibe_spawn_fd)==8,"spawn map ABI");
#endif
