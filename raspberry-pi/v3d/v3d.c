/* VC4 fixed-function offscreen rasterization, ported from the authorized
 * VibeOS Pi Zero 2 W backend. The platform supplies MMIO, mailbox and DMA. */
#include "v3d.h"
#include "v3d_cl.h"
#include "v3d_draw.h"
#include "v3d_blit.h"

static struct v3d_platform platform;
#define V3D(off) (platform.registers[(off) / sizeof(uint32_t)])
#define v3d_log(...) do { if (platform.log) platform.log(__VA_ARGS__); } while (0)
#define IDENT0 0x000u
#define IDENT1 0x004u
#define IDENT2 0x008u
#define L2CACTL 0x020u
#define SLCACTL 0x024u
#define CT0CS 0x100u
#define CT1CS 0x104u
#define CT0EA 0x108u
#define CT0CA 0x110u
#define BFC 0x134u
#define BPOA 0x308u
#define BPOS 0x30cu
#define ERRSTAT 0xf20u
#define VPMBASE 0x504u
#define VPACNTL 0x500u
#define SQRSV0 0x410u
#define SQRSV1 0x414u
#define CT0LC 0x120u
#define CT0PC 0x128u
#define BPCA 0x300u
#define BPCS 0x304u
#define INTCTL 0x030u
#define DBGE 0xf00u
#define FDBGO 0xf04u
#define FDBGB 0xf08u
#define FDBGR 0xf0cu
#define FDBGS 0xf10u
#define CT1EA 0x10cu
#define CT1CA 0x114u
#define PCS 0x130u
#define RFC 0x138u
#define CT_RUN (1u << 5)
#define CT_ERR (1u << 3)
#define CT_RESET (1u << 15)
#define GUARD 0xa53c91e7u
#define PIXELS (64u * 64u)
static uint8_t cl[64] __attribute__((aligned(64)));
/* Keep buffers permanently reserved, even on timeout. */
static struct {
    uint32_t before[1024];
    uint32_t pixels[PIXELS];
    uint32_t after[1024];
} surface __attribute__((aligned(4096)));

static inline void barrier(void) {
#ifndef V3D_HOST_TEST
 asm volatile("dsb sy" ::: "memory");
#endif
}
static void clean(const void *p, size_t length) {
    platform.dma_clean(platform.context, p, length);
    barrier();
}

static void invalidate(const void *p, size_t length) {
    barrier();
    platform.dma_invalidate(platform.context, p, length);
    barrier();
}

static uint32_t bus(const void *p, size_t length) {
    uint32_t address = platform.dma_address(platform.context, p, length);
    return address && length && length - 1 <= UINT32_MAX - address ? address : 0;
}

static uint32_t time_us(void) {
    return platform.time_us(platform.context);
}

static int expired(uint32_t start, uint32_t interval) {
    return (uint32_t)(time_us() - start) >= interval;
}

static int idle(void) {
    return !((V3D(CT0CS) | V3D(CT1CS)) & CT_RUN) && !(V3D(PCS) & 15u);
}
static int clear_test(uint32_t color) {
    uint32_t target = bus(surface.pixels, sizeof(surface.pixels));
    uint32_t commands = bus(cl, sizeof(cl));
    if (!target || !commands || !idle()) return -1;
    for (unsigned i = 0; i < 1024; ++i) surface.before[i] = surface.after[i] = GUARD;
    for (unsigned i = 0; i < PIXELS; ++i) surface.pixels[i] = ~color;
    size_t n = v3d_build_clear_cl(cl, sizeof(cl), target, color);
    if (n != V3D_CLEAR_CL_BYTES) return -2;
    clean(&surface, sizeof(surface));
    clean(cl, sizeof(cl));
    V3D(L2CACTL) = 4; /* invalidate V3D L2 */
    V3D(SLCACTL) = 0x0f0f0f0fu; /* invalidate slice caches */
    barrier();
    uint32_t prev = V3D(RFC) & 255u;
    uint32_t start = time_us();
    V3D(CT1CA) = commands;
    barrier(); V3D(CT1EA) = commands + (uint32_t)n; barrier();
    int done = 0;
    while (!expired(start, 200000)) {
        if (V3D(CT1CS) & CT_ERR) break;
        if ((V3D(RFC) & 255u) != prev && idle()) { done = 1; break; }
    }
    uint32_t elapsed = time_us() - start;
    uint32_t status = V3D(CT1CS), frames = V3D(RFC);
    if (!done) {
        V3D(CT1CS) = CT_RESET; barrier();
        uint32_t stop = time_us();
        while (!idle() && !expired(stop, 100000)) { }
        v3d_log("[V3D] FAIL completion CT1CS=%08x RFC=%08x PCS=%08x idle=%d\n",
               status, frames, V3D(PCS), idle());
        return -3;
    }
    invalidate(&surface, sizeof(surface));
    for (unsigned i = 0; i < 1024; ++i) {
        if (surface.before[i] != GUARD || surface.after[i] != GUARD) {
            v3d_log("[V3D] FAIL guard changed at %u\n", i); return -4;
        }
    }
    unsigned bad = 0;
    /* volatile reads prevent stale compiler values from masking GPU writes. */
    volatile uint32_t *pixels = surface.pixels;
    for (unsigned i = 0; i < PIXELS; ++i) if (pixels[i] != color) ++bad;
    v3d_log("[V3D] clear=%08x sample=%08x bad=%u time_us=%u RFC=%u\n",
           color, pixels[0], bad, elapsed, frames & 255u);
    return bad ? -5 : 0;
}
/* Private persistent buffers. Nothing in these buffers is supplied as a GPU
 * address by an application. No free/reuse following a failed GPU job. */
static uint8_t bcl[ V3D_BIN_MAX_BYTES ] __attribute__((aligned(64)));
static uint8_t rcl[ V3D_RENDER_MAX_BYTES ] __attribute__((aligned(64)));
/* Dedicated, bounded binning and overflow memory, never shared with userspace. */
static uint8_t tilemem[512u*1024u] __attribute__((aligned(4096)));
static uint8_t spillmem[512u*1024u] __attribute__((aligned(4096)));
static uint8_t tilestate[4096] __attribute__((aligned(4096)));
static uint32_t shader[16] __attribute__((aligned(64)));
static uint32_t uniforms[V3D_MAX_TRIANGLES][16] __attribute__((aligned(64)));
static uint8_t record[V3D_MAX_TRIANGLES][64] __attribute__((aligned(64)));
static uint8_t vertices[V3D_MAX_TRIANGLES][64] __attribute__((aligned(64)));
static uint8_t indices[64] __attribute__((aligned(64)));
static struct {
    uint32_t before[1024];
    uint32_t pixels[V3D_MAX_SIDE*V3D_MAX_SIDE];
    uint32_t after[1024];
} draw_surface __attribute__((aligned(4096)));
static uint32_t blit_shader[V3D_BLIT_SHADER_WORDS] __attribute__((aligned(64)));
static uint32_t blit_uniforms[2][V3D_BLIT_UNIFORM_WORDS] __attribute__((aligned(64)));
static uint8_t blit_record[2][V3D_BLIT_RECORD_BYTES] __attribute__((aligned(64)));
static uint8_t blit_vertices[2][V3D_BLIT_VERTEX_BYTES] __attribute__((aligned(64)));
static uint8_t blit_index[V3D_BLIT_INDEX_BYTES] __attribute__((aligned(64)));
static uint8_t blit_bcl[V3D_BLIT_BCL_MAX_BYTES] __attribute__((aligned(64)));
static uint8_t blit_rcl[V3D_BLIT_RCL_MAX_BYTES] __attribute__((aligned(64)));
static uint8_t blit_tilestate[V3D_BLIT_TILESTATE_BYTES] __attribute__((aligned(4096)));
static uint32_t blit_test_src[100u * 75u] __attribute__((aligned(4096)));
static struct { uint32_t pixels[160u * 120u]; uint32_t guard[1024]; } blit_test_dst __attribute__((aligned(4096)));
static int ready, failed, busy, batch_ready, blit_ready, configured;
static uint32_t snapshot[V3D_MAX_TRIANGLES*7];
/* Shared DMA buffers stay exclusively owned across binning and render. */
/* The Pi bring-up executes on CPU0 only, with DAIF masked and MMU off.
 * Exclusive accesses are not safe on the default Device memory mapping.
 * Keep the original atomic implementation for the future SMP kernel. */
static int acquire(void) {
#ifdef V3D_DIAG_SINGLE_CORE
    if (busy) return 0;
    busy = 1;
    barrier();
    return 1;
#else
    return !__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE);
#endif
}

static void release(void) {
#ifdef V3D_DIAG_SINGLE_CORE
    barrier();
    busy = 0;
#else
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
#endif
}

static void set_ready(int value) {
#ifdef V3D_DIAG_SINGLE_CORE
    barrier();
    ready = value;
#else
    __atomic_store_n(&ready, value, __ATOMIC_RELEASE);
#endif
}
static void disable(void) {
    failed = 1;
    set_ready(0);
}

static int clear_pending;
static uint32_t clear_color,clear_start,clear_prev;
int v3d_clear_begin(uint32_t color){
 if(!v3d_available()||failed)return -1;
 if(!acquire())return -2;
 uint32_t target=bus(surface.pixels,sizeof(surface.pixels)),commands=bus(cl,sizeof(cl));
 if(!target||!commands||!idle()){release();return -3;}
 size_t n=v3d_build_clear_cl(cl,sizeof(cl),target,color);
 if(n!=V3D_CLEAR_CL_BYTES){release();return -3;}
 for(unsigned i=0;i<1024;i++)surface.before[i]=surface.after[i]=GUARD;
 for(unsigned i=0;i<PIXELS;i++)surface.pixels[i]=~color;
 clean(&surface,sizeof(surface));clean(cl,sizeof(cl));
 V3D(L2CACTL)=4;V3D(SLCACTL)=0x0f0f0f0fu;barrier();
 clear_color=color;clear_prev=V3D(RFC)&255u;clear_start=time_us();clear_pending=1;
 V3D(CT1CA)=commands;barrier();V3D(CT1EA)=commands+(uint32_t)n;barrier();
 return 0;
}
/* Poll once; no spin or sleep. Output is copied only after verified completion.
 * Private DMA storage is permanently reserved after any uncertain failure. */
int v3d_clear_poll(uint32_t *out,unsigned count){
 if(!clear_pending||!out||count!=PIXELS)return -1;
 int rc=0;
 if((V3D(CT1CS)&CT_ERR)||(V3D(PCS)&(1u<<8)))rc=-2;
 else if((V3D(RFC)&255u)!=clear_prev&&idle()){
  invalidate(&surface,sizeof(surface));
  for(unsigned i=0;i<1024;i++)if(surface.before[i]!=GUARD||surface.after[i]!=GUARD){rc=-3;break;}
  if(!rc)for(unsigned i=0;i<PIXELS;i++)if(surface.pixels[i]!=clear_color){rc=-3;break;}
  if(!rc){for(unsigned i=0;i<PIXELS;i++)out[i]=surface.pixels[i];clear_pending=0;release();return 1;}
 }else if(!expired(clear_start,200000u))return 0;
 else rc=-4;
 V3D(CT1CS)=CT_RESET;barrier();clear_pending=0;disable();release();return rc;
}
static int submit(unsigned thread, uint32_t address, size_t len) {
    unsigned cs=thread?CT1CS:CT0CS, ca=thread?CT1CA:CT0CA;
    unsigned ea=thread?CT1EA:CT0EA, counter=thread?RFC:BFC;
    if (!idle() || !address || !len || len > UINT32_MAX - address) return -1;
    uint32_t prev=V3D(counter)&255u, start=time_us();
    /* Preserve overflow status for the current binning job; clear only the
     * completion flag for this executor before submitting. */
    V3D(INTCTL)=thread?1u:2u; barrier();
    V3D(ca)=address; barrier(); V3D(ea)=address+(uint32_t)len; barrier();
    while (!expired(start,200000)) {
        if ((V3D(cs)&CT_ERR) || (V3D(PCS)&(1u<<8))) break;
        if ((V3D(counter)&255u)!=prev && idle()) return 0;
    }
    v3d_log("[V3D] job FAIL CT%uCS=%08x PCS=%08x BFC=%u RFC=%u ERRSTAT=%08x\n",
        thread,V3D(cs),V3D(PCS),V3D(BFC)&255,V3D(RFC)&255,V3D(ERRSTAT));
    /* Capture the actual hardware position before resetting the executor. */
    v3d_log("[V3D] CT%u CA=%08x EA=%08x start=%08x len=%u LC=%08x PC=%08x\n",
        thread,V3D(ca),V3D(ea),address,(unsigned)len,
        V3D(CT0LC+4u*thread),V3D(CT0PC+4u*thread));
    v3d_log("[V3D] pool CA=%08x remaining=%08x INTCTL=%08x\n",
        V3D(BPCA),V3D(BPCS),V3D(INTCTL));
    v3d_log("[V3D] VPMBASE=%08x VPACNTL=%08x SQRSV0=%08x SQRSV1=%08x\n",
        V3D(VPMBASE),V3D(VPACNTL),V3D(SQRSV0),V3D(SQRSV1));
    v3d_log("[V3D] debug E=%08x O=%08x B=%08x R=%08x S=%08x\n",
        V3D(DBGE),V3D(FDBGO),V3D(FDBGB),V3D(FDBGR),V3D(FDBGS));
    V3D(cs)=CT_RESET; barrier();
    disable(); /* no further work, even if reset appears to succeed */
    return -2;
}
static void set_vertex(unsigned t,unsigned n,int x,int y) {
    uint8_t *p=vertices[t]+n*12u;
    v3d_emit16(p,(uint16_t)(x*16)); v3d_emit16(p+2,(uint16_t)(y*16));
    v3d_emit32(p+4,0x3f800000); v3d_emit32(p+8,0x3f800000);
}
static void blit_vertex(unsigned t,unsigned n,int x,int y) {
    uint8_t *p=blit_vertices[t]+n*12u;
    v3d_emit16(p,(uint16_t)(x*16)); v3d_emit16(p+2,(uint16_t)(y*16));
    v3d_emit32(p+4,0x3f800000); v3d_emit32(p+8,0x3f800000);
}
static int blit_execute(void *dst,unsigned dst_w,unsigned dst_h,unsigned dst_pitch,
                        const void *src,unsigned src_w,unsigned src_h,unsigned src_stride,
                        uint32_t background) {
    if (!dst || !src || !dst_w || !dst_h || !src_w || !src_h ||
        dst_w > V3D_BLIT_MAX_TILES_X*64u || dst_h > V3D_BLIT_MAX_TILES_Y*64u ||
        src_w > 1920u || src_h > 1080u || dst_pitch != dst_w*4u ||
        src_stride < src_w*4u || src_stride > 8192u || (src_stride & 3u) ||
        ((uintptr_t)src & 3u) || ((uintptr_t)dst & 3u)) return -2;
    uint64_t sx = (((uint64_t)src_w << 12) + dst_w/2u) / dst_w;
    uint64_t sy = (((uint64_t)src_h << 12) + dst_h/2u) / dst_h;
    if (!sx || !sy || sx > 0xffffffffu || sy > 0xffffffffu ||
        (uint64_t)(dst_w-1u)*sx >= (1u << 24) ||
        (uint64_t)(dst_h-1u)*sy >= (1u << 24)) return -2;
    unsigned tx=(dst_w+63u)/64u, ty=(dst_h+63u)/64u, tiles=tx*ty;
    if (!tiles || tiles > V3D_BLIT_MAX_TILES || 48u*tiles > sizeof(blit_tilestate)) return -2;
    uint32_t ta=bus(tilemem,sizeof(tilemem)), sp=bus(spillmem,sizeof(spillmem));
    uint32_t ts=bus(blit_tilestate,sizeof(blit_tilestate));
    uint32_t sr=bus(blit_record,sizeof(blit_record));
    uint32_t ix=bus(blit_index,sizeof(blit_index));
    uint32_t sc=bus(blit_shader,sizeof(blit_shader));
    uint32_t un=bus(blit_uniforms,sizeof(blit_uniforms));
    uint32_t vt=bus(blit_vertices,sizeof(blit_vertices));
    uint32_t bc=bus(blit_bcl,sizeof(blit_bcl));
    uint32_t rc=bus(blit_rcl,sizeof(blit_rcl));
    uint32_t target=bus(dst,(size_t)dst_h*dst_pitch);
    uint32_t source=bus(src,(size_t)src_h*src_stride);
    if (!ta||!ts||!sp||!sr||!ix||!sc||!un||!vt||!bc||!rc||!target||!source||!idle()) return -4;
    if (target & 4095u) return -2;
    uint32_t seg=ta&0xf0000000u;
    if (((ta+sizeof(tilemem)-1)&0xf0000000u)!=seg ||
        (sp&0xf0000000u)!=seg || ((sp+sizeof(spillmem)-1)&0xf0000000u)!=seg ||
        (ts&0xf0000000u)!=seg || ((ts+sizeof(blit_tilestate)-1)&0xf0000000u)!=seg) return -4;
    size_t shader_words=v3d_build_blit_shader(blit_shader,sizeof(blit_shader)/sizeof(blit_shader[0]));
    if (!shader_words) return -5;
    uint32_t max_offset=(uint32_t)((uint64_t)src_h*src_stride - 4u);
    for (unsigned t=0;t<2u;++t) {
        blit_uniforms[t][0]=src_stride;
        blit_uniforms[t][1]=(uint32_t)sx;
        blit_uniforms[t][2]=(uint32_t)sy;
        blit_uniforms[t][3]=max_offset;
        blit_uniforms[t][4]=source;
        for (unsigned j=5;j<V3D_BLIT_UNIFORM_WORDS;++j) blit_uniforms[t][j]=0;
        blit_record[t][0]=1; blit_record[t][1]=12; blit_record[t][2]=1; blit_record[t][3]=0;
        v3d_emit32(blit_record[t]+4,sc);
        v3d_emit32(blit_record[t]+8,un+t*sizeof(blit_uniforms[0]));
        v3d_emit32(blit_record[t]+12,vt+t*sizeof(blit_vertices[0]));
    }
    blit_vertex(0,0,-1,-1); blit_vertex(0,1,(int)dst_w+1,-1); blit_vertex(0,2,(int)dst_w+1,(int)dst_h+1);
    blit_vertex(1,0,-1,-1); blit_vertex(1,1,(int)dst_w+1,(int)dst_h+1); blit_vertex(1,2,-1,(int)dst_h+1);
    blit_index[0]=0; blit_index[1]=1; blit_index[2]=2;
    for (unsigned i=3;i<sizeof(blit_index);++i) blit_index[i]=0;
    size_t state_bytes=(size_t)48u*tiles;
    for (size_t i=0;i<state_bytes;++i) blit_tilestate[i]=0;
    size_t bn=v3d_bin_blit(blit_bcl,sizeof(blit_bcl),ta,sizeof(tilemem),ts,
                           dst_w,dst_h,sr,sr+sizeof(blit_record[0]),ix,2);
    size_t rn=v3d_render_blit(blit_rcl,sizeof(blit_rcl),target,ta,background,dst_w,dst_h);
    if (bn!=39u+19u*2u || rn!=36u+9u*tiles) return -5;
    clean(tilemem,sizeof(tilemem)); clean(spillmem,sizeof(spillmem));
    clean(blit_tilestate,state_bytes);
    clean(blit_shader,shader_words*4u);
    clean(blit_uniforms,sizeof(blit_uniforms));
    clean(blit_record,sizeof(blit_record));
    clean(blit_vertices,sizeof(blit_vertices));
    clean(blit_index,sizeof(blit_index));
    clean(blit_bcl,bn); clean(blit_rcl,rn);
    V3D(INTCTL)=15u; barrier();
    V3D(BPOA)=sp; barrier(); V3D(BPOS)=sizeof(spillmem); barrier();
    V3D(L2CACTL)=4; V3D(SLCACTL)=0x0f0f0f0fu; barrier();
    if (submit(0,bc,bn)) { disable(); return -6; }
    barrier();
    if (submit(1,rc,rn)) { disable(); return -7; }
    invalidate(dst,(size_t)dst_h*dst_pitch);
    return 0;
}
int v3d_blit_available(void) {
#ifdef V3D_DIAG_SINGLE_CORE
    return ready && blit_ready;
#else
    return __atomic_load_n(&ready,__ATOMIC_ACQUIRE) && __atomic_load_n(&blit_ready,__ATOMIC_ACQUIRE);
#endif
}
int v3d_blit(void *dst,unsigned dst_w,unsigned dst_h,unsigned dst_pitch,
             const void *src,unsigned src_w,unsigned src_h,unsigned src_stride,
             uint32_t background) {
    if (!v3d_blit_available()) return -1;
    if (!acquire()) return -2;
    int rc = ready && !failed && blit_ready ?
        blit_execute(dst,dst_w,dst_h,dst_pitch,src,src_w,src_h,src_stride,background) : -1;
    release(); return rc;
}
static int draw_batch(unsigned side,const uint32_t *tri,unsigned count,uint32_t bg,int verbose) {
    if (!v3d_valid_side(side)||!tri||!count||count>V3D_MAX_TRIANGLES) return -3;
    for(unsigned t=0;t<count;++t) {
        const uint32_t *v=tri+t*7;
        for(unsigned j=0;j<6;++j) if(v[j]>=side) return -3;
        int x0=v[0],y0=v[1],x1=v[2],y1=v[3],x2=v[4],y2=v[5];
        if((x1-x0)*(y2-y0)==(x2-x0)*(y1-y0)) return -3;
    }
    uint32_t ta=bus(tilemem,sizeof(tilemem)), ts=bus(tilestate,sizeof(tilestate));
    uint32_t sp=bus(spillmem,sizeof(spillmem));
    uint32_t sr=bus(record,sizeof(record)), ix=bus(indices,sizeof(indices));
    uint32_t sc=bus(shader,sizeof(shader)), un=bus(uniforms,sizeof(uniforms));
    uint32_t vt=bus(vertices,sizeof(vertices)), bc=bus(bcl,sizeof(bcl));
    uint32_t rc=bus(rcl,sizeof(rcl)), dst=bus(draw_surface.pixels,sizeof(draw_surface.pixels));
    if (!ta||!ts||!sp||!sr||!ix||!sc||!un||!vt||!bc||!rc||!dst||!idle()) return -4;
    /* VC4 binner addressing erratum: keep both pools in one 256 MiB segment. */
    uint32_t seg=ta&0xf0000000u;
    if (((ta+sizeof(tilemem)-1)&0xf0000000u)!=seg ||
        (sp&0xf0000000u)!=seg || ((sp+sizeof(spillmem)-1)&0xf0000000u)!=seg ||
        (ts&0xf0000000u)!=seg || ((ts+sizeof(tilestate)-1)&0xf0000000u)!=seg) return -4;
    for (unsigned i=0;i<sizeof(tilemem);++i) tilemem[i]=0;
    for (unsigned i=0;i<sizeof(tilestate);++i) tilestate[i]=0;
    for (unsigned i=0;i<sizeof(spillmem);++i) spillmem[i]=0;
    for (unsigned i=0;i<1024;++i) draw_surface.before[i]=draw_surface.after[i]=GUARD;
    for (unsigned i=0;i<V3D_MAX_SIDE*V3D_MAX_SIDE;++i) draw_surface.pixels[i]=~bg;
    v3d_flat_shader(shader);
    for(unsigned t=0;t<count;++t) {
        const uint32_t *v=tri+t*7;
        uniforms[t][0]=v[6];
        record[t][0]=1; record[t][1]=12; record[t][2]=1; record[t][3]=0;
        v3d_emit32(record[t]+4,sc);
        v3d_emit32(record[t]+8,un+t*sizeof(uniforms[0]));
        v3d_emit32(record[t]+12,vt+t*sizeof(vertices[0]));
        set_vertex(t,0,v[0],v[1]); set_vertex(t,1,v[2],v[3]); set_vertex(t,2,v[4],v[5]);
    }
    indices[0]=0; indices[1]=1; indices[2]=2;
    size_t bn=v3d_bin_batch(bcl,sizeof(bcl),ta,sizeof(tilemem),ts,sr,ix,side,count);
    size_t rn=v3d_render_batch(rcl,sizeof(rcl),dst,ta,bg,side);
    if(bn!=39u+19u*count||rn!=36u+9u*(side/64)*(side/64)) return -5;
    clean(tilemem,sizeof(tilemem)); clean(tilestate,sizeof(tilestate));
    clean(spillmem,sizeof(spillmem));
    clean(shader,sizeof(shader)); clean(uniforms,sizeof(uniforms));
    clean(record,sizeof(record)); clean(vertices,sizeof(vertices)); clean(indices,sizeof(indices));
    clean(bcl,sizeof(bcl)); clean(rcl,sizeof(rcl)); clean(&draw_surface,sizeof(draw_surface));
    /* Clear stale interrupt status, provide one bounded overflow block. */
    V3D(INTCTL)=15u; barrier();
    V3D(BPOA)=sp; barrier(); V3D(BPOS)=sizeof(spillmem); barrier();
    if(verbose) v3d_log("[V3D] v0.3 bin pool=%08x size=%u spill=%08x size=%u INTCTL=%08x\n",
           ta,(unsigned)sizeof(tilemem),sp,(unsigned)sizeof(spillmem),V3D(INTCTL));
    V3D(L2CACTL)=4; V3D(SLCACTL)=0x0f0f0f0fu; barrier();
    if (submit(0,bc,bn)) { disable(); return -6; }
    if(verbose) v3d_log("[V3D] bin PASS BFC=%u CT0CS=%08x PCS=%08x INTCTL=%08x spill_left=%u\n",
           V3D(BFC)&255,V3D(CT0CS),V3D(PCS),V3D(INTCTL),V3D(BPOS));
    /* Binning has stopped; consume exactly one semaphore in RCL. */
    barrier();
    if (submit(1,rc,rn)) { disable(); return -7; }
    invalidate(&draw_surface,sizeof(draw_surface));
    for (unsigned i=0;i<1024;++i) if (draw_surface.before[i]!=GUARD||draw_surface.after[i]!=GUARD) {
        disable(); return -8;
    }
    /* Detect writes beyond the selected render target, even within the
     * larger statically reserved framebuffer. */
    for(unsigned i=side*side;i<V3D_MAX_SIDE*V3D_MAX_SIDE;++i)
        if(draw_surface.pixels[i]!=~bg) { disable(); return -8; }
    return 0;
}
static int draw(int x0,int y0,int x1,int y1,int x2,int y2,uint32_t color,uint32_t bg) {
    uint32_t t[7]={(uint32_t)x0,(uint32_t)y0,(uint32_t)x1,(uint32_t)y1,(uint32_t)x2,(uint32_t)y2,color};
    return draw_batch(128,t,1,bg,0);
}
int v3d_available(void) {
#ifdef V3D_DIAG_SINGLE_CORE
    return ready;
#else
    return __atomic_load_n(&ready, __ATOMIC_ACQUIRE);
#endif
}
int v3d_triangle(int x0,int y0,int x1,int y1,int x2,int y2,
                      uint32_t color,uint32_t bg,uint32_t *out,unsigned count) {
    if (!out || count!=V3D_DRAW_PIXELS || !v3d_available()) return -1;
    if (!acquire()) return -2;
    int rc=ready&&!failed?draw(x0,y0,x1,y1,x2,y2,color,bg):-1;
    if (!rc) {
        volatile uint32_t *src=draw_surface.pixels;
        for (unsigned i=0;i<count;++i) out[i]=src[i];
    }
    release(); return rc;
}
int v3d_batch(unsigned side,const uint32_t *triangles,unsigned count,
                   uint32_t background,uint32_t *out,unsigned out_count) {
    if(!v3d_valid_side(side)||!triangles||!out||!count||count>V3D_MAX_TRIANGLES||
       out_count!=side*side||!v3d_available()) return -1;
    if(!acquire()) return -2;
    for(unsigned i=0;i<count*7;++i) snapshot[i]=triangles[i];
    int rc=ready&&!failed&&batch_ready?draw_batch(side,snapshot,count,background,0):-1;
    if(!rc) {
        volatile uint32_t *src=draw_surface.pixels;
        for(unsigned i=0;i<out_count;++i) out[i]=src[i];
    }
    release(); return rc;
}
/* Two overlapping, differently coloured draws with known interior pixels.
 * Verify all pixels sufficiently far from the analytic triangle edges. */
static int batch_selftest(unsigned side) {
    unsigned scale=side/128;
    const uint32_t bg=0xff101010u, a=0xffd04020u, b=0xff2080e0u;
    uint32_t t[14]={8*scale,8*scale,90*scale,8*scale,8*scale,90*scale,a,
                    48*scale,8*scale,120*scale,8*scale,48*scale,80*scale,b};
    uint32_t start=time_us();
    int rc=draw_batch(side,t,2,bg,1);
    if(rc) return rc;
    volatile uint32_t *p=draw_surface.pixels;
    unsigned bad=0, ca=0,cb=0,cc=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        uint32_t c=p[y*side+x];
        if(c==a) ++ca; else if(c==b) ++cb; else if(c==bg) ++cc; else ++bad;
        int edge1=(int)(x+y)-(int)(98*scale), edge2=(int)(x+y)-(int)(128*scale);
        if(x==8*scale||y==8*scale||x==48*scale||(edge1>=-2&&edge1<=2)||(edge2>=-2&&edge2<=2)) continue;
        int ina=x>8*scale&&y>8*scale&&edge1<0;
        int inb=x>48*scale&&y>8*scale&&edge2<0;
        if(c!=(inb?b:ina?a:bg)) ++bad;
    }
    v3d_log("[V3D] batch %ux%u colors=%u/%u bg=%u bad=%u us=%u\n",side,side,ca,cb,cc,bad,time_us()-start);
    return bad||!ca||!cb||!cc?-9:0;
}
static int blit_selftest(void) {
    const uint32_t bg=0xff135724u;
    for (unsigned y=0;y<75u;++y) for (unsigned x=0;x<100u;++x)
        blit_test_src[y*100u+x]=0xff000000u | (y<<16) | (x<<8) | ((x+y)&255u);
    for (unsigned i=0;i<sizeof(blit_test_dst.pixels)/sizeof(blit_test_dst.pixels[0]);++i)
        blit_test_dst.pixels[i]=~bg;
    for (unsigned i=0;i<sizeof(blit_test_dst.guard)/sizeof(blit_test_dst.guard[0]);++i)
        blit_test_dst.guard[i]=GUARD;
    uint32_t start=time_us();
    clean(blit_test_src,sizeof(blit_test_src));
    clean(blit_test_dst.pixels,sizeof(blit_test_dst.pixels));
    int rc=blit_execute(blit_test_dst.pixels,160,120,160*4,
                        blit_test_src,100,75,100*4,bg);
    if (rc) { v3d_log("[V3D] FAIL blit job rc=%d\n",rc); return rc; }
    volatile uint32_t *out=blit_test_dst.pixels;
    unsigned bad=0;
    for (unsigned y=0;y<120u;++y) for (unsigned x=0;x<160u;++x) {
        unsigned sx=(x*5u)/8u, sy=(y*5u)/8u;
        uint32_t want=blit_test_src[sy*100u+sx];
        if (out[y*160u+x]!=want) ++bad;
    }
    for (unsigned i=0;i<sizeof(blit_test_dst.guard)/sizeof(blit_test_dst.guard[0]);++i)
        if (blit_test_dst.guard[i]!=GUARD) ++bad;
    v3d_log("[V3D] blit 100x75->160x120 sample=%08x bad=%u us=%u\n",
            out[(60u*160u)+80u],bad,time_us()-start);
    return bad?-10:0;
}
static int triangle_selftest(uint32_t color) {
    const uint32_t bg=0xff101010u;
    uint32_t start=time_us();
    int rc=draw(8,8,120,8,8,120,color,bg);
    if (rc) return rc;
    volatile uint32_t *p=draw_surface.pixels;
    unsigned fg=0, back=0, bad=0;
    for (unsigned y=0;y<128;++y) for (unsigned x=0;x<128;++x) {
        uint32_t c=p[y*128+x];
        if(c==color) ++fg; else if(c==bg) ++back; else ++bad;
        /* Exclude all edge-adjacent pixels; verify both sides across tiles. */
        if(x>=10&&y>=10&&x+y<=125) { if(c!=color) ++bad; }
        if(x<6||y<6||x+y>=131) { if(c!=bg) ++bad; }
    }
    v3d_log("[V3D] triangle color=%08x sample=%08x fg=%u bg=%u bad=%u us=%u BFC=%u RFC=%u\n",
           color,p[20*128+20],fg,back,bad,time_us()-start,V3D(BFC)&255,V3D(RFC)&255);
    return bad||!fg||!back?-9:0;
}
static int probe_device(void) {
    v3d_log("[V3D] Experimental VC4 probe (offscreen, no GLES)\n");
    v3d_log("[V3D] calling mailbox enable QPU\n");
    int rc = platform.enable_qpu(platform.context);
    v3d_log("[V3D] Enable QPU mailbox rc=%d\n", rc);
    if (rc) return rc;
    v3d_log("[V3D] reading IDENT0 MMIO\n");
    uint32_t id = V3D(IDENT0);
    v3d_log("[V3D] IDENT0=%08x\n", id);
    if (id != 0x02443356u) { v3d_log("[V3D] FAIL unexpected identity\n"); return -19; }
    uint32_t info = V3D(IDENT1);
    v3d_log("[V3D] IDENT1=%08x IDENT2=%08x slices=%u QPUs/slice=%u\n",
           info, V3D(IDENT2), (info >> 4) & 15u, (info >> 8) & 15u);
    /* Equal RGBA bytes make the check independent of channel ordering. */
    rc = clear_test(0x4a4a4a4au);
    if (!rc) rc = clear_test(0xb7b7b7b7u);
    v3d_log("[V3D] %s (rc=%d)\n", rc ? "FAIL offscreen clear" : "PASS two GPU tile clears, 8192 verified pixels", rc);
    if (rc) return rc;
    /* VC4's graphics pipeline needs the VPM memory. Linux initializes
     * VPMBASE to zero to reserve no VPM for direct user QPU programs.
     * Only change it after the known-good clear tests and while idle. */
    if (!idle()) { v3d_log("[V3D] FAIL pipeline not idle before VPM init\n"); return -5; }
    uint32_t old_vpm=V3D(VPMBASE);
    V3D(VPMBASE)=0; barrier();
    v3d_log("[V3D] v0.3 VPMBASE before=%08x after=%08x\n",old_vpm,V3D(VPMBASE));
    if (V3D(VPMBASE)!=0) { v3d_log("[V3D] FAIL VPM init\n"); return -5; }
    rc=triangle_selftest(0xff656565u);
    if (!rc) rc=triangle_selftest(0xffb3b3b3u);
    v3d_log("[V3D] %s (rc=%d)\n", rc?"FAIL triangle; runtime disabled":"PASS two QPU triangles, runtime enabled",rc);
    if(rc) return rc;
    rc=batch_selftest(128);
    if(!rc) rc=batch_selftest(256);
    batch_ready=!rc;
    set_ready(!failed);
    v3d_log("[V3D] %s (rc=%d)\n",rc?"FAIL batch; batch disabled":"PASS batch 128/256; runtime enabled",rc);
    int brc=batch_ready?blit_selftest():-1;
#ifdef V3D_DIAG_SINGLE_CORE
    blit_ready=!brc;
#else
    __atomic_store_n(&blit_ready,!brc,__ATOMIC_RELEASE);
#endif
    v3d_log("[V3D] %s (rc=%d)\n",brc?"FAIL TMU blit; CPU presentation retained":"PASS V3D TMU scale blit 100x75 to 160x120",brc);
    return failed ? -5 : 0;
}

int v3d_probe(const struct v3d_platform *ops) {
    if (!ops || !ops->registers || ((uintptr_t)ops->registers & 3u) ||
        !ops->dma_address || !ops->dma_clean || !ops->dma_invalidate ||
        !ops->time_us || !ops->enable_qpu) return -22;
    if (!acquire()) return -16;
    if (configured) { release(); return -16; }
    configured = 1;
    platform = *ops;
    int result = probe_device();
    if (result) disable();
    release();
    return result;
}
