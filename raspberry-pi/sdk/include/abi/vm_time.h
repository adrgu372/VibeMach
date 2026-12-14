#ifndef VIBEMACH_TIME_ABI_H
#define VIBEMACH_TIME_ABI_H

#include <stdint.h>

enum vm_clock_id { VM_CLOCK_MONOTONIC, VM_CLOCK_REALTIME };
enum vm_time_call { VM_SYS_CLOCK_GET = 69, VM_SYS_NANOSLEEP = 70 };

struct vm_time {
    uint64_t seconds;
    uint64_t nanoseconds;
};

#endif
