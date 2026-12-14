#include "extent-run.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void free_blocks(unsigned char *bitmap, unsigned start, unsigned count) {
    for (unsigned i = start; i < start + count; i++)
        bitmap[i / 8] &= (unsigned char)~(1u << (i % 8));
}

int main(void) {
    unsigned char bitmap[16];
    memset(bitmap, 0xff, sizeof(bitmap));
    free_blocks(bitmap, 1, 21);
    free_blocks(bitmap, 24, 16);
    free_blocks(bitmap, 41, 5);
    free_blocks(bitmap, 104, 24);
    struct ex_run run = ex_pick_run(bitmap, 2, 128, 16);
    assert(run.start == 24 && run.blocks == 16);
    run = ex_pick_run(bitmap, 2, 128, 18);
    assert(run.start == 2 && run.blocks == 18);
    run = ex_pick_run(bitmap, 2, 128, 32);
    assert(run.start == 104 && run.blocks == 24);
    run = ex_pick_run(bitmap, 2, 112, 31);
    assert(run.start == 2 && run.blocks == 20);
    assert(!ex_pick_run(bitmap, 46, 104, 16).blocks);
    puts("[HOST] PASS EXT4 free-run selection, best fit, fragmentation and bounds");
    return 0;
}
