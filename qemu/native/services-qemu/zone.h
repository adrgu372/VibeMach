#ifndef VIBEMACH_ZONE_H
#define VIBEMACH_ZONE_H

#include <stddef.h>
#include "vm_pages.h"

#define ZONE_SLABS 4u
#define ZONE_MIN_OBJECT 64u

struct zone_slab {
    uint64_t used;
    unsigned frame;
};

struct vm_zone {
    struct vp_pool *pool;
    size_t stride;
    unsigned slots;
    struct zone_slab slab[ZONE_SLABS];
};

/* Kernel callers serialize a zone with the same lock as its frame pool. */
static inline int zone_init(struct vm_zone *zone, struct vp_pool *pool, size_t object) {
    if (!pool || !object || object > VP_SIZE) return -22;
    size_t stride = (object + 15u) & ~(size_t)15u;
    if (stride < ZONE_MIN_OBJECT) stride = ZONE_MIN_OBJECT;
    *zone = (struct vm_zone){ .pool = pool, .stride = stride,
                             .slots = (unsigned)(VP_SIZE / stride) };
    return 0;
}

static inline void *zone_alloc(struct vm_zone *zone) {
    uint64_t valid = UINT64_MAX >> (64u - zone->slots);
    struct zone_slab *slab = 0, *empty = 0;
    for (unsigned i = 0; i < ZONE_SLABS; i++) {
        struct zone_slab *candidate = &zone->slab[i];
        if (!candidate->frame) {
            if (!empty) empty = candidate;
        } else if (candidate->used != valid) {
            slab = candidate;
            break;
        }
    }
    if (!slab) {
        if (!empty) return 0;
        empty->frame = vp_alloc(zone->pool);
        if (!empty->frame) return 0;
        slab = empty;
    }
    unsigned index = (unsigned)__builtin_ctzll(valid & ~slab->used);
    slab->used |= UINT64_C(1) << index;
    unsigned char *p = (unsigned char *)vp_address(zone->pool, slab->frame) + index * zone->stride;
    for (size_t i = 0; i < zone->stride; i++) p[i] = 0;
    return p;
}

static inline int zone_free(struct vm_zone *zone, const void *object) {
    uintptr_t address = (uintptr_t)object;
    for (unsigned i = 0; i < ZONE_SLABS; i++) {
        struct zone_slab *slab = &zone->slab[i];
        if (!slab->frame) continue;
        uintptr_t base = (uintptr_t)vp_address(zone->pool, slab->frame);
        uintptr_t offset = address - base;
        if (address < base || offset >= VP_SIZE) continue;
        if (offset % zone->stride || offset / zone->stride >= zone->slots) return -22;
        uint64_t bit = UINT64_C(1) << (offset / zone->stride);
        if (!(slab->used & bit)) return -2;
        slab->used &= ~bit;
        if (!slab->used) {
            if (vp_put(zone->pool, slab->frame)) return -5;
            slab->frame = 0;
        }
        return 0;
    }
    return -2;
}

#endif
