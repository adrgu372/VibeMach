#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "v3d_draw.h"

static uint32_t word(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(void) {
    const uint32_t target = 0xc0100000, tiles = 0xc0200000, state = 0xc0300000;
    const uint32_t record = 0xc0400000, index = 0xc0500000, color = 0xff123456;
    uint8_t bytes[V3D_BIN_MAX_BYTES + 1];

    memset(bytes, 0xee, sizeof(bytes));
    assert(!v3d_build_clear_cl(bytes, 38, target, color));
    assert(!v3d_build_clear_cl(bytes, sizeof(bytes), target + 1, color));
    assert(bytes[0] == 0xee);
    assert(v3d_build_clear_cl(bytes, sizeof(bytes), target, color) == 39);
    assert(bytes[0] == 114 && word(bytes + 1) == color);
    assert(bytes[24] == 113 && word(bytes + 25) == target);
    assert(bytes[38] == 25 && bytes[39] == 0xee);

    memset(bytes, 0xee, sizeof(bytes));
    assert(!v3d_bin_batch(bytes, sizeof(bytes), tiles, 4096, state, record, index, 192, 1));
    assert(!v3d_bin_batch(bytes, sizeof(bytes), tiles, 4096, state, record, index, 256, 33));
    assert(!v3d_bin_batch(bytes, V3D_BIN_MAX_BYTES - 1, tiles, 4096, state, record, index, 256, 32));
    assert(bytes[0] == 0xee);
    size_t bin = v3d_bin_batch(bytes, sizeof(bytes), tiles, 4096, state, record, index, 256, 32);
    assert(bin == V3D_BIN_MAX_BYTES);
    assert(bytes[0] == 112 && word(bytes + 1) == tiles);
    assert(bytes[13] == 4 && bytes[14] == 4);
    for (unsigned i = 0; i < 32; ++i) {
        size_t packet = 37 + i * 19;
        assert(bytes[packet] == 65 && word(bytes + packet + 1) == record + 64 * i);
        assert(bytes[packet + 5] == 32);
    }
    assert(bytes[bin - 2] == 7 && bytes[bin - 1] == 4 && bytes[bin] == 0xee);

    for (unsigned side = 128; side <= 256; side += 128) {
        memset(bytes, 0xee, sizeof(bytes));
        unsigned diameter = side / 64;
        unsigned count = diameter * diameter;
        size_t length = 36 + 9 * count;
        assert(!v3d_render_batch(bytes, length - 1, target, tiles, color, side));
        assert(bytes[0] == 0xee);
        assert(v3d_render_batch(bytes, sizeof(bytes), target, tiles, color, side) == length);
        assert(bytes[38] == 8); /* Wait for binning completion. */
        size_t offset = 35;
        for (unsigned tile = 0; tile < count; ++tile) {
            assert(bytes[offset++] == 115);
            assert(bytes[offset++] == tile % diameter);
            assert(bytes[offset++] == tile / diameter);
            if (!tile) ++offset;
            assert(bytes[offset++] == 17);
            assert(word(bytes + offset) == tiles + 32 * tile);
            offset += 4;
            assert(bytes[offset++] == (tile + 1 == count ? 25 : 24));
        }
        assert(offset == length && bytes[length] == 0xee);
    }
    puts("[HOST] PASS VC4 clear, binning, and render packets, bounds and tile addresses");
    return 0;
}
