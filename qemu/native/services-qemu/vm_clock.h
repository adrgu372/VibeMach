#ifndef VIBEMACH_CLOCK_H
#define VIBEMACH_CLOCK_H

#include "abi/vm_time.h"

#define VM_NS_PER_SECOND UINT64_C(1000000000)
#define VM_MAX_SLEEP_NS (UINT64_C(60) * VM_NS_PER_SECOND)

static inline struct vm_time vm_time_from_ticks(uint64_t ticks, uint32_t hz, uint64_t offset) {
    return (struct vm_time){
        .seconds = offset + ticks / hz,
        .nanoseconds = ((ticks % hz) * VM_NS_PER_SECOND) / hz
    };
}

static inline int vm_sleep_deadline(uint64_t now, uint32_t hz, uint64_t ns, uint64_t *deadline) {
    if (!hz || ns > VM_MAX_SLEEP_NS) return -22;
    /* Round up so an early timer tick can never shorten the requested sleep.
     * With a 32-bit ARM counter frequency, the fractional product fits. */
    uint64_t ticks = (ns / VM_NS_PER_SECOND) * hz +
        ((ns % VM_NS_PER_SECOND) * hz + VM_NS_PER_SECOND - 1) / VM_NS_PER_SECOND;
    if (ticks > UINT64_MAX - now) return -75;
    *deadline = now + ticks;
    return 0;
}

#endif
