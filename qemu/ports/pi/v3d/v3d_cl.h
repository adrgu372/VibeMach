#ifndef VIBE_V3D_CL_H
#define VIBE_V3D_CL_H
#include <stdint.h>
#include <stddef.h>
/* VC4 packet encodings from the VideoCore IV architecture and vc4_packet.h.
 * Only a fixed 64x64, linear RGBA8888 target is supported in this probe.
 * No externally supplied control lists or GPU addresses are accepted. */
#define V3D_CLEAR_CL_BYTES 39u
static inline void v3d_emit16(uint8_t *p, uint16_t x) {
    p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8);
}
static inline void v3d_emit32(uint8_t *p, uint32_t x) {
    v3d_emit16(p, (uint16_t)x); v3d_emit16(p + 2, (uint16_t)(x >> 16));
}
static inline size_t v3d_build_clear_cl(uint8_t *p, size_t cap,
                                         uint32_t bus, uint32_t color) {
    if (cap < V3D_CLEAR_CL_BYTES || !bus || (bus & 4095u)) return 0;
    size_t i = 0;
    p[i++] = 114; /* clear colors */
    v3d_emit32(p + i, color); i += 4;
    v3d_emit32(p + i, color); i += 4;
    v3d_emit32(p + i, 0x00ffffff); i += 4; /* depth and VG mask */
    p[i++] = 0; /* stencil */
    p[i++] = 115; p[i++] = 0; p[i++] = 0;
    p[i++] = 28; /* store None: initialize tile buffer with clear color */
    v3d_emit16(p + i, 0); i += 2;
    v3d_emit32(p + i, 0); i += 4;
    /* VC4 hardware requires clear colors before render mode setup. */
    p[i++] = 113; /* tile rendering mode */
    v3d_emit32(p + i, bus); i += 4;
    v3d_emit16(p + i, 64); i += 2;
    v3d_emit16(p + i, 64); i += 2;
    v3d_emit16(p + i, 4); i += 2; /* RGBA8888, linear, no MSAA */
    p[i++] = 115; p[i++] = 0; p[i++] = 0;
    p[i++] = 25; /* store tile and end frame */
    return i;
}
#endif
