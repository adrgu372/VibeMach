#include "zone.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(VP_SIZE) unsigned char memory[8][VP_SIZE];

int main(void) {
    uint16_t refs[8];
    struct vp_pool pool;
    struct vm_zone zone;
    vp_init(&pool, refs, 8, (uintptr_t)memory);
    assert(zone_init(&zone, &pool, 0) == -22);
    assert(!zone_init(&zone, &pool, 51));
    assert(zone.slots == 64 && zone.stride == 64);
    unsigned char *items[4 * 64];
    for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        items[i] = zone_alloc(&zone);
        assert(items[i] && (uintptr_t)items[i] % 64 == 0);
        memset(items[i], 0x5c, zone.stride);
    }
    assert(!zone_alloc(&zone) && pool.used == 4);
    assert(zone_free(&zone, items[17] + 1) == -22);
    assert(!zone_free(&zone, items[17]) && zone_free(&zone, items[17]) == -2);
    unsigned char *same = zone_alloc(&zone);
    assert(same == items[17]);
    for (unsigned i = 0; i < zone.stride; i++) assert(!same[i]);
    for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); i++) assert(!zone_free(&zone, items[i]));
    assert(!pool.used && zone_free(&zone, same) == -2);
    puts("[HOST] PASS slab alignment, capacity, clearing, reuse and empty-page retirement");
    return 0;
}
