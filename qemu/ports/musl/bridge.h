/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VIBEMACH_MUSL_BRIDGE_H
#define VIBEMACH_MUSL_BRIDGE_H
#include <stdint.h>
#include <stddef.h>
/* All Linux syscall numbers are interpreted in EL0. Only the native
 * VM_SYS_* ABI is sent to SVC #0. Unsupported calls return -ENOSYS. */
long __vibe_musl_syscall(long nr,long a,long b,long c,long d,long e,long f);
long vm_musl_native(unsigned n,uint64_t a,uint64_t b,uint64_t c);
struct vm_musl_iovec { void *base; size_t len; };
/* 64-bit Linux socket message layout, including musl's padding. */
struct vm_musl_msghdr {
    uint64_t name;uint32_t namelen,pad0;
    uint64_t iov,iovlen,control,controllen;
    uint32_t flags,pad1;
};
struct vm_musl_cmsg {uint64_t length;int32_t level,type;};
_Static_assert(sizeof(struct vm_musl_msghdr)==56,"Linux msg ABI");
_Static_assert(sizeof(struct vm_musl_cmsg)==16,"Linux cmsg ABI");
struct vm_musl_timespec { int64_t sec, nsec; };
/* Linux AArch64 kstat wire format, distinct from vm_stat. */
struct vm_musl_kstat {
    uint64_t dev,ino;
    uint32_t mode,nlink,uid,gid;
    uint64_t rdev,pad;
    int64_t size;
    int32_t blksize,pad2;
    int64_t blocks,at_sec,at_nsec,mt_sec,mt_nsec,ct_sec,ct_nsec;
    uint32_t unused[2];
};
_Static_assert(sizeof(struct vm_musl_kstat)==128,"AArch64 stat ABI");
#endif
