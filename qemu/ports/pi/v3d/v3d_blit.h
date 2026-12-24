#ifndef VIBE_V3D_BLIT_H
#define VIBE_V3D_BLIT_H
#include "v3d_cl.h"
/* VC4 QPU fragment shader for linear-source scaling/compositing. The shader
 * samples 32-bit words through TMU direct lookups, the same linear-memory
 * path Mesa uses for UBOs, and writes RGBA8888 tiles with a full-screen pair
 * of clipped triangles. No application-supplied GPU addresses are accepted. */
#define V3D_BLIT_MAX_TILES_X 30u
#define V3D_BLIT_MAX_TILES_Y 17u
#define V3D_BLIT_MAX_TILES (V3D_BLIT_MAX_TILES_X * V3D_BLIT_MAX_TILES_Y)
#define V3D_BLIT_TILESTATE_BYTES 32768u
#define V3D_BLIT_RCL_MAX_BYTES 8192u
#define V3D_BLIT_BCL_MAX_BYTES 256u
#define V3D_BLIT_SHADER_WORDS 128u
#define V3D_BLIT_UNIFORM_WORDS 16u
#define V3D_BLIT_RECORD_BYTES 64u
#define V3D_BLIT_VERTEX_BYTES 64u
#define V3D_BLIT_INDEX_BYTES 64u

/* QPU register mux values. */
enum {
    V3D_QPU_R0 = 0, V3D_QPU_R1, V3D_QPU_R2, V3D_QPU_R3, V3D_QPU_R4, V3D_QPU_R5,
    V3D_QPU_A, V3D_QPU_B
};
enum {
    V3D_QPU_A_NOP = 0, V3D_QPU_A_ADD = 12, V3D_QPU_A_SHR = 14,
    V3D_QPU_A_SHL = 17, V3D_QPU_A_MIN = 18, V3D_QPU_A_OR = 21
};
enum { V3D_QPU_M_NOP = 0, V3D_QPU_M_MUL24 = 2 };
enum {
    V3D_QPU_R_UNIF = 32, V3D_QPU_R_NOP = 39, V3D_QPU_R_XY_PIXEL_COORD = 41
};
enum {
    V3D_QPU_W_NOP = 39, V3D_QPU_W_TLB_COLOR_ALL = 46, V3D_QPU_W_TMU0_S = 56
};
enum {
    V3D_QPU_SIG_NONE = 1, V3D_QPU_SIG_PROG_END = 3,
    V3D_QPU_SIG_WAIT_FOR_SCOREBOARD = 4, V3D_QPU_SIG_SCOREBOARD_UNLOCK = 5,
    V3D_QPU_SIG_LOAD_TMU0 = 10, V3D_QPU_SIG_LOAD_IMM = 14
};

static inline uint64_t v3d_qpu_field(uint32_t value, unsigned lo, unsigned hi) {
    uint64_t mask = ((uint64_t)1 << (hi - lo + 1)) - 1;
    return ((uint64_t)value & mask) << lo;
}
static inline uint64_t v3d_qpu_put(uint64_t inst, unsigned lo, unsigned hi, uint32_t value) {
    uint64_t mask = (((uint64_t)1 << (hi - lo + 1)) - 1) << lo;
    return (inst & ~mask) | v3d_qpu_field(value, lo, hi);
}
static inline uint64_t v3d_qpu_base(void) {
    uint64_t inst = 0;
    inst = v3d_qpu_put(inst, 38, 43, V3D_QPU_W_NOP);
    inst = v3d_qpu_put(inst, 32, 37, V3D_QPU_W_NOP);
    inst = v3d_qpu_put(inst, 18, 23, V3D_QPU_R_NOP);
    inst = v3d_qpu_put(inst, 12, 17, V3D_QPU_R_NOP);
    inst = v3d_qpu_put(inst, 60, 63, V3D_QPU_SIG_NONE);
    return inst;
}
static inline uint64_t v3d_qpu_set_raddr(uint64_t inst, uint32_t mux, uint32_t addr) {
    if (mux == V3D_QPU_A) inst = v3d_qpu_put(inst, 18, 23, addr);
    else if (mux == V3D_QPU_B) inst = v3d_qpu_put(inst, 12, 17, addr);
    return inst;
}
static inline uint64_t v3d_qpu_add_dst(uint64_t inst, uint32_t mux, uint32_t addr) {
    if (mux <= V3D_QPU_R5) inst = v3d_qpu_put(inst, 38, 43, 32u + mux);
    else {
        inst = v3d_qpu_put(inst, 38, 43, addr);
        if (mux == V3D_QPU_B) inst |= (uint64_t)1 << 44;
    }
    return inst;
}
static inline uint64_t v3d_qpu_mul_dst(uint64_t inst, uint32_t mux, uint32_t addr) {
    if (mux <= V3D_QPU_R5) inst = v3d_qpu_put(inst, 32, 37, 32u + mux);
    else {
        inst = v3d_qpu_put(inst, 32, 37, addr);
        if (mux == V3D_QPU_A) inst |= (uint64_t)1 << 44;
    }
    return inst;
}
static inline uint64_t v3d_qpu_nop(void) { return v3d_qpu_base(); }
static inline uint64_t v3d_qpu_sig(uint64_t inst, uint32_t sig) {
    return v3d_qpu_put(inst, 60, 63, sig);
}
static inline uint64_t v3d_qpu_mov(uint32_t dst_mux, uint32_t dst_addr,
                                   uint32_t src_mux, uint32_t src_addr) {
    uint64_t inst = v3d_qpu_base();
    inst = v3d_qpu_add_dst(inst, dst_mux, dst_addr);
    inst = v3d_qpu_put(inst, 24, 28, V3D_QPU_A_OR);
    inst = v3d_qpu_put(inst, 49, 51, 1);
    inst = v3d_qpu_put(inst, 9, 11, src_mux);
    inst = v3d_qpu_put(inst, 6, 8, src_mux);
    inst = v3d_qpu_set_raddr(inst, src_mux, src_addr);
    return inst;
}
static inline uint64_t v3d_qpu_alu(uint32_t op, uint32_t dst_mux, uint32_t dst_addr,
                                   uint32_t s0_mux, uint32_t s0_addr,
                                   uint32_t s1_mux, uint32_t s1_addr) {
    uint64_t inst = v3d_qpu_base();
    inst = v3d_qpu_add_dst(inst, dst_mux, dst_addr);
    inst = v3d_qpu_put(inst, 24, 28, op);
    inst = v3d_qpu_put(inst, 49, 51, 1);
    inst = v3d_qpu_put(inst, 9, 11, s0_mux);
    inst = v3d_qpu_put(inst, 6, 8, s1_mux);
    inst = v3d_qpu_set_raddr(inst, s0_mux, s0_addr);
    inst = v3d_qpu_set_raddr(inst, s1_mux, s1_addr);
    return inst;
}
static inline uint64_t v3d_qpu_mul(uint32_t op, uint32_t dst_mux, uint32_t dst_addr,
                                   uint32_t s0_mux, uint32_t s0_addr,
                                   uint32_t s1_mux, uint32_t s1_addr) {
    uint64_t inst = v3d_qpu_base();
    inst = v3d_qpu_mul_dst(inst, dst_mux, dst_addr);
    inst = v3d_qpu_put(inst, 29, 31, op);
    inst = v3d_qpu_put(inst, 46, 48, 1);
    inst = v3d_qpu_put(inst, 3, 5, s0_mux);
    inst = v3d_qpu_put(inst, 0, 2, s1_mux);
    inst = v3d_qpu_set_raddr(inst, s0_mux, s0_addr);
    inst = v3d_qpu_set_raddr(inst, s1_mux, s1_addr);
    return inst;
}
static inline uint64_t v3d_qpu_load_imm(uint32_t dst_mux, uint32_t dst_addr, uint32_t value) {
    uint64_t inst = 0;
    inst = v3d_qpu_add_dst(inst, dst_mux, dst_addr);
    inst = v3d_qpu_put(inst, 32, 37, V3D_QPU_W_NOP);
    inst = v3d_qpu_put(inst, 49, 51, 1);
    inst = v3d_qpu_put(inst, 46, 48, 1);
    inst = v3d_qpu_sig(inst, V3D_QPU_SIG_LOAD_IMM);
    return inst | value;
}
static inline size_t v3d_build_blit_shader(uint32_t *words, size_t capacity_words) {
    if (!words || capacity_words < 2 * 37u) return 0;
    uint64_t code[37];
    size_t n = 0;
#define SHADER(x) do { if (n >= 37u) return 0; code[n++] = (x); } while (0)
    /* x/y are integer window coordinates. A-file holds primary values;
     * B-file holds secondary operands so every ADD/MUL has one A and one B
     * source. Uniforms arrive in shader order: pitch, scale_x, scale_y,
     * max_offset, then the linear source base address consumed by TMU. */
    SHADER(v3d_qpu_mov(V3D_QPU_A, 0, V3D_QPU_A, V3D_QPU_R_XY_PIXEL_COORD));
    SHADER(v3d_qpu_mov(V3D_QPU_A, 1, V3D_QPU_B, V3D_QPU_R_XY_PIXEL_COORD));
    SHADER(v3d_qpu_mov(V3D_QPU_B, 5, V3D_QPU_A, V3D_QPU_R_UNIF)); /* pitch */
    SHADER(v3d_qpu_mov(V3D_QPU_B, 3, V3D_QPU_A, V3D_QPU_R_UNIF)); /* scale x */
    SHADER(v3d_qpu_mov(V3D_QPU_B, 4, V3D_QPU_A, V3D_QPU_R_UNIF)); /* scale y */
    SHADER(v3d_qpu_mov(V3D_QPU_B, 7, V3D_QPU_A, V3D_QPU_R_UNIF)); /* max offset */
    SHADER(v3d_qpu_load_imm(V3D_QPU_B, 1, 12)); /* fixed-point shift */
    SHADER(v3d_qpu_load_imm(V3D_QPU_B, 2, 2));  /* byte scale */
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_mul(V3D_QPU_M_MUL24, V3D_QPU_A, 6, V3D_QPU_A, 0, V3D_QPU_B, 3));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_alu(V3D_QPU_A_SHR, V3D_QPU_A, 6, V3D_QPU_A, 6, V3D_QPU_B, 1));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_alu(V3D_QPU_A_SHL, V3D_QPU_B, 6, V3D_QPU_A, 6, V3D_QPU_B, 2));
    SHADER(v3d_qpu_mul(V3D_QPU_M_MUL24, V3D_QPU_A, 7, V3D_QPU_A, 1, V3D_QPU_B, 4));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_alu(V3D_QPU_A_SHR, V3D_QPU_A, 7, V3D_QPU_A, 7, V3D_QPU_B, 1));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_mul(V3D_QPU_M_MUL24, V3D_QPU_A, 8, V3D_QPU_A, 7, V3D_QPU_B, 5));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_alu(V3D_QPU_A_ADD, V3D_QPU_A, 8, V3D_QPU_A, 8, V3D_QPU_B, 6));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_alu(V3D_QPU_A_MIN, V3D_QPU_A, 8, V3D_QPU_A, 8, V3D_QPU_B, 7));
    SHADER(v3d_qpu_nop());
    /* Direct TMU lookup: clamped linear byte offset + source base uniform. */
    SHADER(v3d_qpu_alu(V3D_QPU_A_ADD, V3D_QPU_B, V3D_QPU_W_TMU0_S,
                       V3D_QPU_A, 8, V3D_QPU_B, V3D_QPU_R_UNIF));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_sig(v3d_qpu_nop(), V3D_QPU_SIG_LOAD_TMU0));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_mov(V3D_QPU_A, 9, V3D_QPU_R4, 0));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_sig(v3d_qpu_nop(), V3D_QPU_SIG_WAIT_FOR_SCOREBOARD));
    SHADER(v3d_qpu_mov(V3D_QPU_A, V3D_QPU_W_TLB_COLOR_ALL, V3D_QPU_A, 9));
    SHADER(v3d_qpu_sig(v3d_qpu_nop(), V3D_QPU_SIG_PROG_END));
    SHADER(v3d_qpu_nop());
    SHADER(v3d_qpu_sig(v3d_qpu_nop(), V3D_QPU_SIG_SCOREBOARD_UNLOCK));
#undef SHADER
    for (size_t i = 0; i < n; ++i) {
        words[i * 2] = (uint32_t)code[i];
        words[i * 2 + 1] = (uint32_t)(code[i] >> 32);
    }
    return n * 2;
}
static inline size_t v3d_bin_blit(uint8_t *p, size_t cap, uint32_t tiles,
                                  uint32_t bytes, uint32_t state,
                                  unsigned width, unsigned height,
                                  uint32_t record0, uint32_t record1,
                                  uint32_t index, unsigned count) {
    unsigned tx = (width + 63u) / 64u, ty = (height + 63u) / 64u;
    size_t need = 39u + 19u * count;
    if (!p || cap < need || !count || count > 2u || !width || !height ||
        !tiles || (tiles & 255u) || !bytes || !state || (state & 15u) ||
        !record0 || !record1 || (record0 & 15u) || (record1 & 15u) ||
        !index || tx == 0 || ty == 0 ||
        tx > V3D_BLIT_MAX_TILES_X || ty > V3D_BLIT_MAX_TILES_Y) return 0;
    size_t i = 0;
#define B(x) p[i++] = (uint8_t)(x)
#define H(x) do { v3d_emit16(p + i, (uint16_t)(x)); i += 2; } while (0)
#define W(x) do { v3d_emit32(p + i, (uint32_t)(x)); i += 4; } while (0)
    B(112); W(tiles); W(bytes); W(state); B(tx); B(ty); B(4);
    B(6); B(56); B(0x32);
    B(102); H(0); H(0); H(width); H(height);
    B(96); B(3); B(0); B(0);
    B(103); H(0); H(0);
    if (count >= 1) {
        B(65); W(record0);
        B(32); B(4); W(3); W(index); W(2);
    }
    if (count >= 2) {
        B(65); W(record1);
        B(32); B(4); W(3); W(index); W(2);
    }
    B(7); B(4);
#undef B
#undef H
#undef W
    return i;
}
static inline size_t v3d_render_blit(uint8_t *p, size_t cap, uint32_t target,
                                     uint32_t tiles, uint32_t clear,
                                     unsigned width, unsigned height) {
    unsigned tx = (width + 63u) / 64u, ty = (height + 63u) / 64u;
    unsigned nt = tx * ty;
    size_t need = 36u + 9u * nt;
    if (!p || cap < need || !width || !height || !target || (target & 4095u) ||
        !tiles || (tiles & 255u) || tx == 0 || ty == 0 ||
        tx > V3D_BLIT_MAX_TILES_X || ty > V3D_BLIT_MAX_TILES_Y) return 0;
    uint8_t prefix[64];
    if (v3d_build_clear_cl(prefix, sizeof(prefix), target, clear) != 39u) return 0;
    size_t i = 0;
    for (; i < 35u; ++i) p[i] = prefix[i];
    v3d_emit16(p + 29, (uint16_t)width);
    v3d_emit16(p + 31, (uint16_t)height);
    for (unsigned tile = 0; tile < nt; ++tile) {
        unsigned x = tile % tx, y = tile / tx;
        p[i++] = 115; p[i++] = (uint8_t)x; p[i++] = (uint8_t)y;
        if (!tile) p[i++] = 8;
        p[i++] = 17; v3d_emit32(p + i, tiles + 32u * tile); i += 4;
        p[i++] = (tile + 1u == nt) ? 25 : 24;
    }
    return i;
}
#endif
