#ifndef VIBEMACH_VIRTIO_MMIO_H
#define VIBEMACH_VIRTIO_MMIO_H

#include <stdint.h>

#define VMMIO_STATUS 0x70u
#define VDESC_NEXT 1u
#define VDESC_WRITE 2u

struct vdesc { uint64_t addr; uint32_t len; uint16_t flags, next; };
struct vused_elem { uint32_t id, len; };

#define VMMIO(base, off) (*(volatile uint32_t *)((base) + (off)))

static inline void vmmio_barrier(void) {
    asm volatile("dsb sy" ::: "memory");
}

static inline uint64_t vmmio_counter(void) {
    uint64_t value;
    asm volatile("isb; mrs %0,cntpct_el0" : "=r"(value));
    return value;
}

static inline uint64_t vmmio_frequency(void) {
    uint64_t frequency;
    asm volatile("mrs %0,cntfrq_el0" : "=r"(frequency));
    return frequency;
}

static inline int vmmio_probe(uintptr_t base, uint32_t device_id) {
    if (VMMIO(base, 0) != UINT32_C(0x74726976) || VMMIO(base, 8) != device_id) return -19;
    return VMMIO(base, 4) == 2 ? 0 : -95;
}

static inline int vmmio_reset(uintptr_t base) {
    VMMIO(base, VMMIO_STATUS) = 0;
    vmmio_barrier();
    return VMMIO(base, VMMIO_STATUS) ? -5 : 0;
}

static inline void vmmio_failed(uintptr_t base) {
    VMMIO(base, VMMIO_STATUS) |= 128;
    vmmio_barrier();
}

static inline int vmmio_features(uintptr_t base, uint32_t allowed, uint32_t *negotiated) {
    if (vmmio_reset(base)) return -5;
    VMMIO(base, VMMIO_STATUS) = 1; /* ACKNOWLEDGE */
    VMMIO(base, VMMIO_STATUS) = 3; /* DRIVER */
    VMMIO(base, 0x14) = 1;
    vmmio_barrier();
    if (!(VMMIO(base, 0x10) & 1)) return -95; /* VIRTIO_F_VERSION_1 */
    VMMIO(base, 0x24) = 1;
    VMMIO(base, 0x20) = 1;
    VMMIO(base, 0x24) = 0;
    VMMIO(base, 0x14) = 0;
    vmmio_barrier();
    *negotiated = VMMIO(base, 0x10) & allowed;
    VMMIO(base, 0x20) = *negotiated;
    VMMIO(base, VMMIO_STATUS) = 11; /* FEATURES_OK */
    vmmio_barrier();
    return VMMIO(base, VMMIO_STATUS) & 8 ? 0 : -95;
}

static inline void vmmio_address(uintptr_t base, unsigned offset, uint64_t bus) {
    VMMIO(base, offset) = (uint32_t)bus;
    VMMIO(base, offset + 4) = (uint32_t)(bus >> 32);
}

static inline int vmmio_config_queue(uintptr_t base,unsigned index, unsigned count, uint64_t desc,
                              uint64_t avail, uint64_t used) {
    if (!count || (count & (count - 1)) || (desc & 15u) || (avail & 1u) || (used & 3u))
        return -22;
    VMMIO(base, 0x30) = index;
    vmmio_barrier();
    if (VMMIO(base, 0x34) < count || VMMIO(base, 0x44)) return -95;
    VMMIO(base, 0x38) = count;
    vmmio_address(base, 0x80, desc);
    vmmio_address(base, 0x90, avail);
    vmmio_address(base, 0xa0, used);
    vmmio_barrier();
    VMMIO(base, 0x44) = 1;
    vmmio_barrier();
    return 0;
}

static inline void vmmio_driver_ok(uintptr_t base){VMMIO(base,VMMIO_STATUS)=15;vmmio_barrier();}
static inline int vmmio_queue(uintptr_t base,unsigned count,uint64_t desc,uint64_t avail,uint64_t used){int r=vmmio_config_queue(base,0,count,desc,avail,used);if(!r)vmmio_driver_ok(base);return r;}

static inline uint32_t vmmio_irq_ack(uintptr_t base) {
    uint32_t pending = VMMIO(base, 0x60) & 3u;
    if (pending) {
        VMMIO(base, 0x64) = pending;
        vmmio_barrier();
    }
    return pending;
}

#endif
