/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VIBEBIOS_H
#define VIBEBIOS_H
#include <stdint.h>
#include <stddef.h>
#define VB_MAGIC UINT32_C(0x5642494f)
#define VB_MAJOR 1u
/* Static, trusted platform interface. Append fields only within a major.
 * No scheduler objects, memory allocator or device structs cross this boundary.
 * All timestamps and relative deadlines use counter ticks. No sleeping in IRQs.
 * cpu_start returns -2 for absent CPUs. Power mode: zero off, one reboot.
 * IRQ claim returns a logical event and an opaque token for completion. */
struct vb_ops {
    uint32_t magic, major, minor, bytes;
    const char *name;
    void (*console_init)(void);
    void (*console_write)(char);
    int (*console_ready)(void);
    int (*console_read)(void);
    uint64_t (*counter)(void);
    uint64_t (*frequency)(void);
    void (*timer_stop)(void);
    void (*timer_arm)(uint64_t);
    void (*irq_init)(uintptr_t);
    void (*irq_cpu)(unsigned);
    void (*ipi)(unsigned);
    int (*claim)(uint64_t *);
    void (*complete)(uint64_t);
    void (*idle)(void);
    long (*cpu_start)(unsigned,uintptr_t);
    void (*power)(unsigned);
};
#define VB_REQUIRED (offsetof(struct vb_ops,power)+sizeof(((struct vb_ops*)0)->power))
static inline int vb_valid(const struct vb_ops *v){
    return v && v->magic==VB_MAGIC && v->major==VB_MAJOR && v->bytes>=VB_REQUIRED &&
        v->name && v->console_init && v->console_write && v->console_ready &&
        v->console_read && v->counter && v->frequency && v->timer_stop &&
        v->timer_arm && v->irq_init && v->irq_cpu && v->ipi && v->claim &&
        v->complete && v->idle && v->cpu_start && v->power;
}
#endif
