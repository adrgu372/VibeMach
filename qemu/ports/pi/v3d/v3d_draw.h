#ifndef VIBE_V3D_DRAW_H
#define VIBE_V3D_DRAW_H
#include "v3d_cl.h"
#define V3D_DRAW_WIDTH 128u
#define V3D_DRAW_HEIGHT 128u
#define V3D_DRAW_PIXELS (V3D_DRAW_WIDTH * V3D_DRAW_HEIGHT)
#define V3D_BIN_BYTES 58u
#define V3D_RENDER_BYTES 72u
#define V3D_MAX_TRIANGLES 32u
#define V3D_MAX_SIDE 256u
#define V3D_RECORD_STRIDE 64u
#define V3D_BIN_MAX_BYTES (39u + 19u * V3D_MAX_TRIANGLES)
#define V3D_RENDER_MAX_BYTES 180u
static inline int v3d_valid_side(unsigned side) { return side==128u || side==256u; }
/* Same packet sequence as hardware-validated 0.2.2, with a record and
 * indexed draw per triangle. All addresses are kernel generated. */
static inline size_t v3d_bin_batch(uint8_t *p, size_t cap,
    uint32_t tiles, uint32_t bytes, uint32_t state, uint32_t record, uint32_t index,
    unsigned side, unsigned count) {
    if (!v3d_valid_side(side)||!count||count>V3D_MAX_TRIANGLES||
        cap<39u+19u*count||!tiles||(tiles&255)||bytes<4096||
        !state||(state&15)||!record||(record&15)||!index||
        record>UINT32_MAX-V3D_RECORD_STRIDE*(count-1)) return 0;
    size_t i=0;
#define B(x) p[i++]=(uint8_t)(x)
#define H(x) do { v3d_emit16(p+i,(uint16_t)(x)); i+=2; } while(0)
#define W(x) do { v3d_emit32(p+i,(uint32_t)(x)); i+=4; } while(0)
    B(112); W(tiles); W(bytes); W(state); B(side/64); B(side/64); B(4);
    B(6); B(56); B(0x32);
    B(102); H(0); H(0); H(side); H(side);
    B(96); B(3); B(0); B(0);
    B(103); H(0); H(0);
    for (unsigned j=0;j<count;++j) {
        B(65); W(record+j*V3D_RECORD_STRIDE);
        B(32); B(4); W(3); W(index); W(2);
    }
    B(7); B(4);
#undef B
#undef H
#undef W
    return i;
}
static inline size_t v3d_render_batch(uint8_t *p, size_t cap,
    uint32_t target, uint32_t tiles, uint32_t clear,unsigned side) {
    if (!v3d_valid_side(side)) return 0;
    unsigned n=side/64, nt=n*n;
    if(cap<36u+9u*nt||!target||(target&4095)||!tiles||(tiles&255)||
       tiles>UINT32_MAX-32u*(nt-1)) return 0;
    uint8_t prefix[64];
    if(v3d_build_clear_cl(prefix,sizeof(prefix),target,clear)!=39) return 0;
    size_t i=0;
    for(;i<35;++i)p[i]=prefix[i];
    v3d_emit16(p+29,(uint16_t)side); v3d_emit16(p+31,(uint16_t)side);
    for(unsigned tile=0;tile<nt;++tile) {
        p[i++]=115; p[i++]=tile%n; p[i++]=tile/n;
        if(tile==0)p[i++]=8;
        p[i++]=17; v3d_emit32(p+i,tiles+32*tile); i+=4;
        p[i++]=(tile==nt-1)?25:24;
    }
    return i;
}
/* Original small fragment shader: read packed color uniform into r0,
 * wait for scoreboard, write tile color, terminate, release scoreboard.
 * Encoded from VC4 QPU instruction fields; no shader compiler required. */
static inline void v3d_flat_shader(uint32_t *p) {
    p[0]=0x15827d80; p[1]=0x10020827; /* mov r0, unif */
    p[2]=0x009e7000; p[3]=0x100009e7; /* no scoreboard wait in first two instructions */
    p[4]=0x009e7000; p[5]=0x400009e7; /* sbwait */
    p[6]=0x159e7000; p[7]=0x10020ba7; /* mov tlbc, r0 */
    p[8]=0x009e7000; p[9]=0x300009e7; /* thrend */
    p[10]=0x009e7000; p[11]=0x100009e7;
    p[12]=0x009e7000; p[13]=0x500009e7; /* sbdone */
}
#endif
