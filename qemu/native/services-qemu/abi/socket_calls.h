/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VIBEMACH_SOCKET_CALLS_H
#define VIBEMACH_SOCKET_CALLS_H
#include <stdint.h>
/* Native operations, distinct from Linux syscall numbers. Socketpairs
 * share the ordinary descriptor table, inheritance and poll semantics. */
enum vm_socket_call {
    VM_SYS_POSIX_SOCKETPAIR=170, VM_SYS_POSIX_SHUTDOWN=171,
    VM_SYS_POSIX_SOCKIO=172, VM_SYS_POSIX_SOCKOPT=173,
    VM_SYS_MEMFD_CREATE=174, VM_SYS_POSIX_FTRUNCATE=175, VM_SYS_MEMFD_MAP=176,
    VM_SYS_POSIX_SOCKMSG=177,
    VM_SYS_NETFD_CREATE=178, VM_SYS_NETFD_CONNECT=179, VM_SYS_NETFD_BIND=180,
    VM_SYS_NETFD_LISTEN=181, VM_SYS_NETFD_ACCEPT=182, VM_SYS_NETFD_NAME=183,
    VM_SYS_NETFD_IO=184, VM_SYS_NETFD_DNS=185, VM_SYS_NETFD_SETOPT=186,
    VM_SYS_FILE_MAP_PRIVATE=206
};
enum vm_socket_shutdown { VM_SHUT_RD, VM_SHUT_WR, VM_SHUT_RDWR };
enum vm_socket_direction { VM_SOCK_RECV, VM_SOCK_SEND };
#define VM_MSG_PEEK 0x02u
#define VM_MSG_DONTWAIT 0x40u
#define VM_MSG_NOSIGNAL 0x4000u
#define VM_SOCKET_IO_MAX 4096u
enum vm_socket_option {
    VM_SOCK_TYPE=1, VM_SOCK_ERROR, VM_SOCK_DOMAIN,
    VM_SOCK_PROTOCOL, VM_SOCK_SNDBUF, VM_SOCK_RCVBUF
};
struct vm_socket_io {
    uint64_t address, length;
    uint32_t direction, flags;
};
_Static_assert(sizeof(struct vm_socket_io)==24,"socket I/O wire layout");
/* Memory-file map: page-aligned shared mapping, no executable permissions. */
struct vm_mem_map {uint64_t length,offset,protection;};
#define VM_SCM_FDS 8u
#define VM_MSG_CMSG_CLOEXEC 0x40000000u
#define VM_MSG_CTRUNC 0x08u
#define VM_MSG_TRUNC 0x20u
#define VM_SOCKET_MSG_MAX 512u
struct vm_socket_msg {
    uint64_t address,length;
    uint32_t direction,flags,count,result_flags;
    int32_t descriptors[VM_SCM_FDS];
};
_Static_assert(sizeof(struct vm_socket_msg)==64,"socket message wire layout");
struct vm_net_addr {uint32_t address;uint16_t port,reserved;};
struct vm_net_io {
    uint64_t address,length;
    uint32_t direction,flags;
    struct vm_net_addr peer;
    uint32_t has_peer,result_flags;
};
_Static_assert(sizeof(struct vm_net_io)==40,"netfd I/O layout");
#endif
