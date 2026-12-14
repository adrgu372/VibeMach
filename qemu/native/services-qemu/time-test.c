#include "vm_clock.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct vm_time stamp = vm_time_from_ticks(125, 100, 1000);
    uint64_t target;
    assert(stamp.seconds == 1001 && stamp.nanoseconds == 250000000);
    assert(!vm_sleep_deadline(10, 100, 1, &target) && target == 11);
    assert(!vm_sleep_deadline(10, 100, 10000000, &target) && target == 11);
    assert(!vm_sleep_deadline(10, 100, 10000001, &target) && target == 12);
    assert(!vm_sleep_deadline(10, UINT32_MAX, VM_MAX_SLEEP_NS, &target));
    assert(target == UINT64_C(60) * UINT32_MAX + 10);
    assert(vm_sleep_deadline(10, 0, 100, &target) == -22);
    assert(vm_sleep_deadline(10, 100, VM_MAX_SLEEP_NS + 1, &target) == -22);
    assert(vm_sleep_deadline(UINT64_MAX, 100, 1, &target) == -75);
    puts("[HOST] PASS counter conversion, sleep rounding and bounds");
    return 0;
}
