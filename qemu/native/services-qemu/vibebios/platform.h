/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_PLATFORM_H
#define VM_PLATFORM_H
#include "abi.h"
/* Separate extension for MMIO discovery. The 1.0 table remains unchanged.
 * Calls occur during single-CPU setup. No struct vk_device crosses the ABI.
 * Values are physical addresses in the boot identity map. */
struct vb_devices_v1 {
    uint32_t magic, major, minor, bytes;
    int (*serial_bind)(uint64_t address);
    int (*rtc_bind)(uint64_t address);
    uint64_t (*rtc_seconds)(void);
    void (*route_irq)(uint32_t irq, uint32_t edge);
};
static inline int vb_devices_valid(const struct vb_devices_v1 *p){
    return p && p->magic==VB_MAGIC && p->major==1 &&
        p->bytes>=offsetof(struct vb_devices_v1,route_irq)+sizeof(p->route_irq) &&
        p->serial_bind && p->rtc_bind && p->rtc_seconds && p->route_irq;
}
extern const struct vb_ops bios;
extern const struct vb_devices_v1 bios_devices;
#endif
