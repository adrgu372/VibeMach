#ifndef VIBEMACH_PHYSMEM_H
#define VIBEMACH_PHYSMEM_H

#include <stddef.h>
#include <stdint.h>

#define PM_PAGE_SIZE 4096u
#define PM_MAX_RANGES 40u

struct pm_range { uint64_t start, size; };

struct pm_map {
    struct pm_range reserved[PM_MAX_RANGES];
    unsigned count;
};

struct pm_plan {
    uint64_t base, ref_table, ref_bytes;
    unsigned pages;
    struct pm_map fixed;
};

static inline int pm_add_range(struct pm_map *map, uint64_t start, uint64_t size) {
    if (!size) return 0;
    if (size > UINT64_MAX - start) return -22;
    if (map->count == PM_MAX_RANGES) return -28;
    map->reserved[map->count++] = (struct pm_range){start, size};
    return 0;
}

/* Place the reference table in usable memory; kernel and DTB are ordinary
 * reservations. Each reservation is rounded outward to whole frames. */
static inline int pm_make_plan(struct pm_plan *out, uint64_t base, uint64_t size,
                               const struct pm_map *map) {
    if (!out || !map || map->count > PM_MAX_RANGES || !size ||
        base % PM_PAGE_SIZE || size % PM_PAGE_SIZE || size > UINT64_MAX - base ||
        size / PM_PAGE_SIZE > UINT32_MAX) return -22;
    uint64_t end = base + size;
    unsigned pages = (unsigned)(size / PM_PAGE_SIZE);
    uint64_t bytes = ((uint64_t)pages * sizeof(uint16_t) + PM_PAGE_SIZE - 1) & ~(uint64_t)(PM_PAGE_SIZE - 1);
    struct pm_plan plan = { .base = base, .pages = pages, .ref_bytes = bytes };
    for (unsigned i = 0; i < map->count; i++) {
        struct pm_range input = map->reserved[i];
        if (!input.size || input.size > UINT64_MAX - input.start) return -22;
        uint64_t lo = input.start, hi = lo + input.size;
        if (hi <= base || lo >= end) continue;
        lo = lo <= base ? base : lo & ~(uint64_t)(PM_PAGE_SIZE - 1);
        hi = hi >= end ? end : (hi + PM_PAGE_SIZE - 1) & ~(uint64_t)(PM_PAGE_SIZE - 1);
        if (pm_add_range(&plan.fixed, lo, hi - lo)) return -28;
    }
    for (uint64_t address = base; address < end && bytes <= end - address;) {
        uint64_t next = address;
        for (unsigned i = 0; i < plan.fixed.count; i++) {
            struct pm_range region = plan.fixed.reserved[i];
            uint64_t hi = region.start + region.size;
            if (address < hi && region.start < address + bytes && hi > next) next = hi;
        }
        if (next != address) { address = next; continue; }
        if (pm_add_range(&plan.fixed, address, bytes)) return -28;
        plan.ref_table = address;
        *out = plan;
        return 0;
    }
    return -12;
}

#endif
