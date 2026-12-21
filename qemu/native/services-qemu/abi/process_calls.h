#ifndef VIBE_PROCESS_CALLS_H
#define VIBE_PROCESS_CALLS_H
#include <stdint.h>
/* Versioned native ABI, all pointers are 64-bit user virtual addresses. */
enum vm_process_call {
    VM_SYS_SPAWN_ARGS = 95, VM_SYS_MAP_ANY = 96,
    VM_SYS_TTY_GETATTR = 97, VM_SYS_TTY_SETATTR = 98,
    VM_SYS_GETRANDOM = 99, VM_SYS_RESTRICT = 100, VM_SYS_CAPS = 101,
    VM_SYS_UDP_BIND = 102, VM_SYS_UDP_SEND = 103, VM_SYS_UDP_RECV = 104,
    VM_SYS_UDP_CLOSE = 105, VM_SYS_NET_INFO = 106, VM_SYS_SHARE_CHILD = 113, VM_SYS_WAIT_NOHANG = 124
};
#define VM_ARG_MAX 16u
#define VM_ARG_BYTES 128u
enum vm_launch_flag { VM_LAUNCH_SUSPENDED=1u };
struct vm_share {uint64_t source,destination,length;uint32_t protection,reserved;};
struct vm_launch { uint32_t argc, envc, flags, reserved; uint64_t argv[VM_ARG_MAX], envp[VM_ARG_MAX]; };
/* Only dropping rights is supported. These are coarse operation classes,
 * not Unix credentials or pathname confinement. */
enum vm_capability { VM_CAP_DISK_WRITE=1u, VM_CAP_MOUNT=2u, VM_CAP_SPAWN=4u, VM_CAP_NETWORK=8u, VM_CAP_ENTROPY=16u, VM_CAP_DISPLAY=32u };
#define VM_CAP_ALL 63u
/* Native termios subset; default raw for compatibility with existing apps. */
enum vm_tty_flag { VM_TTY_ICANON=1u, VM_TTY_ECHO=2u, VM_TTY_ICRNL=4u, VM_TTY_ONLCR=8u };
#define VM_TTY_FLAGS 15u
struct vm_termios { uint32_t flags; uint8_t erase, kill, eof, reserved; };
#endif
