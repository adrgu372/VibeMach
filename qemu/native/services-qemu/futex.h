#ifndef VIBEMACH_FUTEX_H
#define VIBEMACH_FUTEX_H

#include "sched.h"

struct vm_futex_waiter {
    uint64_t address, ticket;
    unsigned process;
};

struct vm_futex_queue {
    struct vm_futex_waiter slot[VM_THREADS];
    uint64_t next;
    uint32_t mask;
};

/* A private futex key is scoped to an address space and is never dereferenced.
 * The scheduler lock covers the compare, wait registration and wake. */
static inline int futex_add(struct vm_futex_queue *queue, unsigned thread,
                            unsigned process, uint64_t address) {
    if (thread >= VM_THREADS || queue->mask & (UINT32_C(1) << thread)) return -22;
    queue->slot[thread] = (struct vm_futex_waiter){address, queue->next++, process};
    queue->mask |= UINT32_C(1) << thread;
    return 0;
}

static inline void futex_remove(struct vm_futex_queue *queue, unsigned thread) {
    queue->mask &= ~(UINT32_C(1) << thread);
}

static inline int futex_pop(struct vm_futex_queue *queue, unsigned process, uint64_t address) {
    int selected = -1;
    uint64_t oldest = 0;
    for (uint32_t pending = queue->mask; pending; pending &= pending - 1) {
        unsigned i = (unsigned)__builtin_ctz(pending);
        const struct vm_futex_waiter *slot = &queue->slot[i];
        if (slot->process != process || slot->address != address) continue;
        uint64_t age = queue->next - slot->ticket;
        if (selected < 0 || age > oldest) {
            selected = (int)i;
            oldest = age;
        }
    }
    if (selected >= 0) futex_remove(queue, (unsigned)selected);
    return selected;
}

#endif
