#include "futex.h"
#include "mutex_sched.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct vm_futex_queue queue = { .next = UINT64_MAX - 1 };
    const uint64_t key = 0x80000040, other = key + 4;
    assert(!futex_add(&queue, 23, 1, key));
    assert(!futex_add(&queue, 0, 2, key));
    assert(!futex_add(&queue, 7, 1, other));
    assert(!futex_add(&queue, 6, 1, key));
    assert(futex_add(&queue, 6, 1, key) == -22);
    assert(futex_pop(&queue, 1, key) == 23);
    assert(futex_pop(&queue, 1, key) == 6);
    assert(futex_pop(&queue, 1, key) == -1);
    assert(futex_pop(&queue, 2, key) == 0);
    futex_remove(&queue, 7);
    assert(futex_pop(&queue, 1, other) == -1 && !queue.mask);
    for (unsigned i = 0; i < VM_THREADS; i++) assert(!futex_add(&queue, i, 0, key));
    for (unsigned i = 0; i < VM_THREADS; i++) assert(futex_pop(&queue, 0, key) == (int)i);
    assert(!queue.mask);
    struct vm_sched sched;
    struct vm_sync mutex = { .owner = -1 };
    vm_init(&sched);
    assert(!vm_mutex_take(&mutex, 1));
    assert(vm_mutex_take(&mutex, 1) == -35);
    sched.thread[2].priority = 5;
    sched.thread[2].state = MUTEX_WAIT;
    sched.thread[3].priority = 3;
    sched.thread[3].state = MUTEX_WAIT;
    assert(vm_mutex_refresh(&sched, &mutex) && sched.thread[1].inherited == 5);
    assert(vm_mutex_next(&sched, &mutex) == -1);
    assert(!vm_mutex_unlock(&sched, &mutex, 1) && !sched.thread[1].inherited);
    assert(vm_mutex_next(&sched, &mutex) == 2);
    sched.thread[2].suspended = 1;
    assert(vm_mutex_next(&sched, &mutex) == 3);
    puts("[HOST] PASS private futex scope, FIFO, cancellation, capacity, ticket wrap and mutex donation");
    return 0;
}
