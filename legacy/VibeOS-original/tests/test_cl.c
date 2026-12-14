#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "../kernel/hal/pizero2w/v3d_cl.h"
int main(void) {
    uint8_t cl[64]; memset(cl, 0xcc, sizeof cl);
    const uint8_t expected[] = {
        114,0x4a,0x4a,0x4a,0x4a,0x4a,0x4a,0x4a,0x4a,255,255,255,0,0,
        115,0,0,28,0,0,0,0,0,0,
        113,0,0x20,0x10,0xc0,64,0,64,0,4,0,
        115,0,0,25
    };
    assert(sizeof expected == V3D_CLEAR_CL_BYTES);
    assert(v3d_build_clear_cl(cl, sizeof cl, 0xc0102000u, 0x4a4a4a4au) == sizeof expected);
    assert(!memcmp(cl, expected, sizeof expected));
    assert(cl[sizeof expected] == 0xcc);
    assert(!v3d_build_clear_cl(cl, 38, 0xc0102000u, 0));
    assert(!v3d_build_clear_cl(cl, sizeof cl, 0xc0102001u, 0));
    puts("PASS control-list encoding, alignment and bounds");
}
