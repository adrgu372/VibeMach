#ifndef VIBEMACH_PORT_CALLS_H
#define VIBEMACH_PORT_CALLS_H

#include <stdint.h>

enum vm_port_call {
    VM_SYS_PORT_CREATE = 62, VM_SYS_PORT_SEND = 63,
    VM_SYS_PORT_RECEIVE = 64, VM_SYS_PORT_DESTROY = 65,
    VM_SYS_PORT_COPY_SEND = 76, VM_SYS_PORT_DEAD_NAME = 77,
    VM_SYS_EXCEPTION_SET = 78, VM_SYS_EXCEPTION_RECEIVE = 79
};

struct vm_exception {
    uint64_t child, esr, far, pc;
};

#endif
