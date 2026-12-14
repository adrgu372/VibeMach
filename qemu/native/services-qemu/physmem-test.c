#include "physmem.h"
#include "vm_pages.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    const uint64_t base = 0x40000000, mib = 1024 * 1024;
    struct pm_plan small, large;
    struct pm_map reservations = {0};
    assert(!pm_add_range(&reservations, base, 9 * mib + 10));
    assert(!pm_add_range(&reservations, base + 9 * mib, mib));
    assert(!pm_add_range(&reservations, base + 64 * mib - 13, 131072));
    assert(!pm_add_range(&reservations, 0x08000000, 0x8000));
    assert(!pm_make_plan(&small, base, 128 * mib, &reservations));
    assert(!pm_make_plan(&large, base, 512 * mib, &reservations));
    assert(small.pages == 32768 && small.ref_bytes == 65536);
    assert(large.pages == 131072 && large.ref_bytes == 262144);
    assert(small.ref_table == base + 10 * mib && large.ref_table == small.ref_table);
    assert(small.fixed.count == 4 && small.fixed.reserved[2].start == base + 64 * mib - PM_PAGE_SIZE);
    assert(pm_make_plan(&large, base, 9 * mib, &reservations) == -12);
    assert(pm_make_plan(&large, base + 1, 128 * mib, &reservations) == -22);
    assert(pm_add_range(&reservations, UINT64_MAX, 1) == -22);
    static uint16_t refs[65540];
    struct vp_pool pool;
    vp_init(&pool, refs, 65540, base);
    assert(!vp_reserve(&pool, 0, 65536) && !vp_reserve(&pool, 0, 1));
    assert(vp_free_count(&pool) == 4 && vp_ref(&pool, 3) && vp_put(&pool, 3));
    unsigned frame = vp_alloc(&pool);
    assert(frame == 65537 && (uint64_t)(uintptr_t)vp_address(&pool, frame) == base + 256 * mib);
    assert(vp_reserve(&pool, 65537, 1) == -22);
    assert(!vp_ref(&pool, frame) && !vp_put(&pool, frame));
    assert(vp_free_count(&pool) == 3);
    assert(!vp_put(&pool, frame) && !vp_address(&pool, frame));
    assert(vp_free_count(&pool) == 4 && vp_alloc(&pool) == frame);
    puts("[HOST] PASS physical memory planning, rounded reservations, high frame IDs and reuse");
    return 0;
}
