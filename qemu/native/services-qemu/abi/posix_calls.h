#ifndef VIBE_POSIX_CALLS_H
#define VIBE_POSIX_CALLS_H
#include <stdint.h>
/* Native subset; values deliberately independent of Linux syscall numbers.
 * fcntl commands and poll event bits use the AArch64 Linux wire values. */
enum vm_posix_call {
    VM_SYS_POSIX_FORK=148, VM_SYS_POSIX_EXEC=149, VM_SYS_POSIX_WAIT=150,
    VM_SYS_POSIX_GETPPID=151, VM_SYS_POSIX_DUP=152, VM_SYS_POSIX_FCNTL=153,
    VM_SYS_POSIX_POLL=154, VM_SYS_POSIX_KILL=155, VM_SYS_POSIX_PIPE2=156
};
#define VM_F_DUPFD 0u
#define VM_F_GETFD 1u
#define VM_F_SETFD 2u
#define VM_F_GETFL 3u
#define VM_F_SETFL 4u
#define VM_F_DUPFD_CLOEXEC 1030u
#define VM_FD_CLOEXEC 1u
#define VM_FL_APPEND 02000u
#define VM_FL_NONBLOCK 04000u
#define VM_POLLIN 1u
#define VM_POLLOUT 4u
#define VM_POLLERR 8u
#define VM_POLLHUP 16u
#define VM_POLLNVAL 32u
#define VM_POLLRDHUP 0x2000u
#define VM_FD_MAX 128u
#define VM_POLL_MAX VM_FD_MAX
struct vm_pollfd { int32_t fd; int16_t events,revents; };
_Static_assert(sizeof(struct vm_pollfd)==8,"poll wire layout");
/* Process-local umask (inherited across fork/spawn, preserved across exec). */
#define VM_SYS_UMASK 209u
#define VM_SYS_CHMOD 211u /* x0: path or fd, x1: mode, x2: fd selector */
#endif
