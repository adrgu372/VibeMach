#ifndef VIBEMACH_SCHED_MUTEX_H
#define VIBEMACH_SCHED_MUTEX_H

#include "sched.h"

/* This mutex is currently scoped to one task. The scheduler lock
 * serializes waiter changes and the owner boost. */
static inline unsigned vm_mutex_refresh(struct vm_sched *sched, const struct vm_sync *mutex) {
    if (mutex->owner < 0) return 0;
    struct vm_slot *owner = &sched->thread[mutex->owner];
    unsigned priority = 0;
    for (unsigned i = 0; i < VM_THREADS; i++) {
        struct vm_slot *slot = &sched->thread[i];
        if (slot->state == MUTEX_WAIT && !slot->suspended && slot->priority > priority)
            priority = slot->priority;
    }
    unsigned increased = priority > owner->priority && priority > owner->inherited;
    owner->inherited = priority;
    return increased;
}

static inline int vm_mutex_unlock(struct vm_sched *sched, struct vm_sync *mutex, unsigned owner) {
    int result = vm_mutex_drop(mutex, owner);
    if (!result) sched->thread[owner].inherited = 0;
    return result;
}

static inline int vm_mutex_next(const struct vm_sched *sched, const struct vm_sync *mutex) {
    if (mutex->owner >= 0) return -1;
    int selected = -1;
    for (unsigned i = 0; i < VM_THREADS; i++) {
        const struct vm_slot *slot = &sched->thread[i];
        if (slot->state != MUTEX_WAIT || slot->suspended) continue;
        if (selected < 0 || slot->priority > sched->thread[selected].priority) selected = (int)i;
    }
    return selected;
}

#endif
