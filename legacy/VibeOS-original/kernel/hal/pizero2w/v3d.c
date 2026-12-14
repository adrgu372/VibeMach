/* Experimental VC4 V3D fixed-function clear probe, Pi Zero 2 W / BCM2710.
 * Runs only at boot, opt-in. No desktop framebuffer or arbitrary GPU jobs.
 * V3D register and packet references in README-V3D.md. */
#include "../hal.h"
#include "../../printf.h"
#include "v3d_cl.h"
#include "v3d_draw.h"
#include "v3d_api.h"
#include <stdint.h>
#include <stddef.h>

#define REG(addr) (*(volatile uint32_t *)(uintptr_t)(addr))
#define MBOX_READ REG(0x3f00b880u)
#define MBOX_STATUS REG(0x3f00b898u)
#define MBOX_WRITE_STATUS REG(0x3f00b8b8u)
#define MBOX_WRITE REG(0x3f00b8a0u)
#define V3D(off) REG(0x3fc00000u + (off))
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
static volatile uint32_t prop[16] __attribute__((aligned(64)));
static uint8_t cl[64] __attribute__((aligned(64)));
/* Keep buffers permanently reserved, even on timeout. */
static struct {
    uint32_t before[1024];
    uint32_t pixels[PIXELS];
    uint32_t after[1024];
} surface __attribute__((aligned(4096)));

static inline void barrier(void) { asm volatile("dsb sy" ::: "memory"); }
static void clean(const void *p, size_t n) {
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)63;
    uintptr_t end = (uintptr_t)p + n;
    for (; a < end; a += 64) asm volatile("dc cvac, %0" :: "r"(a) : "memory");
    barrier();
}
static void invalidate(const void *p, size_t n) {
    uintptr_t a = (uintptr_t)p & ~(uintptr_t)63;
    uintptr_t end = (uintptr_t)p + n;
    barrier();
    for (; a < end; a += 64) asm volatile("dc ivac, %0" :: "r"(a) : "memory");
    barrier();
}
static uint32_t bus(const void *p, size_t n) {
    uintptr_t a = (uintptr_t)p;
    /* VibeOS boot-pi.S identity maps low RAM. Reject peripheral/invalid ranges. */
    if (!n || a < 0x80000u || a >= 0x1c000000u || n > 0x1c000000u - a) return 0;
    return (uint32_t)a | 0xc0000000u;
}
static int expired(uint32_t start, uint32_t us) {
    return (uint32_t)(hal_get_time_us() - start) >= us;
}
/* Single synchronous boot-time property transaction. No mailbox calls from IRQ
 * while this transaction is active. Check exact response address/channel. */
static int enable_qpu(void) {
    uint32_t a = bus((const void *)prop, sizeof(prop));
    if (!a) return -1;
    prop[0] = 28; prop[1] = 0;
    prop[2] = 0x00030012u; prop[3] = 4; prop[4] = 0;
    prop[5] = 1; prop[6] = 0;
    clean((const void *)prop, sizeof(prop));
    uint64_t daif;
    asm volatile("mrs %0, daif\nmsr daifset, #0xf" : "=r"(daif) :: "memory");
    int rc = -2;
    uint32_t start = hal_get_time_us();
    while (MBOX_WRITE_STATUS & 0x80000000u) {
        if (expired(start, 250000)) goto done;
    }
    barrier(); MBOX_WRITE = a | 8u; barrier();
    rc = -3; start = hal_get_time_us();
    while (!expired(start, 250000)) {
        if (MBOX_STATUS & 0x40000000u) continue;
        if (MBOX_READ != (a | 8u)) continue;
        invalidate((const void *)prop, sizeof(prop));
        rc = (prop[1] == 0x80000000u && prop[4] == 0x80000004u) ? 0 : -4;
        break;
    }
done:
    asm volatile("msr daif, %0" :: "r"(daif) : "memory");
    return rc;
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
    uint32_t start = hal_get_time_us();
    V3D(CT1CA) = commands;
    barrier(); V3D(CT1EA) = commands + (uint32_t)n; barrier();
    int done = 0;
    while (!expired(start, 200000)) {
        if (V3D(CT1CS) & CT_ERR) break;
        if ((V3D(RFC) & 255u) != prev && idle()) { done = 1; break; }
    }
    uint32_t elapsed = hal_get_time_us() - start;
    uint32_t status = V3D(CT1CS), frames = V3D(RFC);
    if (!done) {
        V3D(CT1CS) = CT_RESET; barrier();
        uint32_t stop = hal_get_time_us();
        while (!idle() && !expired(stop, 100000)) { }
        printf("[V3D] FAIL completion CT1CS=%08x RFC=%08x PCS=%08x idle=%d\n",
               status, frames, V3D(PCS), idle());
        return -3;
    }
    invalidate(&surface, sizeof(surface));
    for (unsigned i = 0; i < 1024; ++i) {
        if (surface.before[i] != GUARD || surface.after[i] != GUARD) {
            printf("[V3D] FAIL guard changed at %u\n", i); return -4;
        }
    }
    unsigned bad = 0;
    /* volatile reads prevent stale compiler values from masking GPU writes. */
    volatile uint32_t *pixels = surface.pixels;
    for (unsigned i = 0; i < PIXELS; ++i) if (pixels[i] != color) ++bad;
    printf("[V3D] clear=%08x sample=%08x bad=%u time_us=%u RFC=%u\n",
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
static volatile int ready, failed, busy, batch_ready;
static uint32_t snapshot[V3D_MAX_TRIANGLES*7];
/* Single-core VibeOS. Mask interrupts only while acquiring/releasing the
 * software ownership flag, never over the GPU polling interval. */
static int acquire(void) {
    uint64_t flags;
    asm volatile("mrs %0, daif\nmsr daifset, #0xf" : "=r"(flags) :: "memory");
    int ok=!busy;
    if (ok) busy=1;
    asm volatile("msr daif, %0" :: "r"(flags) : "memory");
    return ok;
}
static void release(void) {
    barrier(); busy=0;
}
static int submit(unsigned thread, uint32_t address, size_t len) {
    unsigned cs=thread?CT1CS:CT0CS, ca=thread?CT1CA:CT0CA;
    unsigned ea=thread?CT1EA:CT0EA, counter=thread?RFC:BFC;
    if (!idle() || !address || !len) return -1;
    uint32_t prev=V3D(counter)&255u, start=hal_get_time_us();
    /* Preserve overflow status for the current binning job; clear only the
     * completion flag for this executor before submitting. */
    V3D(INTCTL)=thread?1u:2u; barrier();
    V3D(ca)=address; barrier(); V3D(ea)=address+(uint32_t)len; barrier();
    while (!expired(start,200000)) {
        if ((V3D(cs)&CT_ERR) || (V3D(PCS)&(1u<<8))) break;
        if ((V3D(counter)&255u)!=prev && idle()) return 0;
    }
    printf("[V3D] job FAIL CT%uCS=%08x PCS=%08x BFC=%u RFC=%u ERRSTAT=%08x\n",
        thread,V3D(cs),V3D(PCS),V3D(BFC)&255,V3D(RFC)&255,V3D(ERRSTAT));
    /* Capture the actual hardware position before resetting the executor. */
    printf("[V3D] CT%u CA=%08x EA=%08x start=%08x len=%u LC=%08x PC=%08x\n",
        thread,V3D(ca),V3D(ea),address,(unsigned)len,
        V3D(CT0LC+4u*thread),V3D(CT0PC+4u*thread));
    printf("[V3D] pool CA=%08x remaining=%08x INTCTL=%08x\n",
        V3D(BPCA),V3D(BPCS),V3D(INTCTL));
    printf("[V3D] VPMBASE=%08x VPACNTL=%08x SQRSV0=%08x SQRSV1=%08x\n",
        V3D(VPMBASE),V3D(VPACNTL),V3D(SQRSV0),V3D(SQRSV1));
    printf("[V3D] debug E=%08x O=%08x B=%08x R=%08x S=%08x\n",
        V3D(DBGE),V3D(FDBGO),V3D(FDBGB),V3D(FDBGR),V3D(FDBGS));
    V3D(cs)=CT_RESET; barrier();
    failed=1; ready=0; /* no further work, even if reset appears to succeed */
    return -2;
}
static void set_vertex(unsigned t,unsigned n,int x,int y) {
    uint8_t *p=vertices[t]+n*12u;
    v3d_emit16(p,(uint16_t)(x*16)); v3d_emit16(p+2,(uint16_t)(y*16));
    v3d_emit32(p+4,0x3f800000); v3d_emit32(p+8,0x3f800000);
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
    if(verbose) printf("[V3D] v0.3 bin pool=%08x size=%u spill=%08x size=%u INTCTL=%08x\n",
           ta,(unsigned)sizeof(tilemem),sp,(unsigned)sizeof(spillmem),V3D(INTCTL));
    V3D(L2CACTL)=4; V3D(SLCACTL)=0x0f0f0f0fu; barrier();
    if (submit(0,bc,bn)) { failed=1; ready=0; return -6; }
    if(verbose) printf("[V3D] bin PASS BFC=%u CT0CS=%08x PCS=%08x INTCTL=%08x spill_left=%u\n",
           V3D(BFC)&255,V3D(CT0CS),V3D(PCS),V3D(INTCTL),V3D(BPOS));
    /* Binning has stopped; consume exactly one semaphore in RCL. */
    barrier();
    if (submit(1,rc,rn)) { failed=1; ready=0; return -7; }
    invalidate(&draw_surface,sizeof(draw_surface));
    for (unsigned i=0;i<1024;++i) if (draw_surface.before[i]!=GUARD||draw_surface.after[i]!=GUARD) {
        failed=1; ready=0; return -8;
    }
    /* Detect writes beyond the selected render target, even within the
     * larger statically reserved framebuffer. */
    for(unsigned i=side*side;i<V3D_MAX_SIDE*V3D_MAX_SIDE;++i)
        if(draw_surface.pixels[i]!=~bg) { failed=1; ready=0; return -8; }
    return 0;
}
static int draw(int x0,int y0,int x1,int y1,int x2,int y2,uint32_t color,uint32_t bg) {
    uint32_t t[7]={(uint32_t)x0,(uint32_t)y0,(uint32_t)x1,(uint32_t)y1,(uint32_t)x2,(uint32_t)y2,color};
    return draw_batch(128,t,1,bg,0);
}
int vibe_v3d_available(void) { return ready && !failed; }
int vibe_v3d_triangle(int x0,int y0,int x1,int y1,int x2,int y2,
                      uint32_t color,uint32_t bg,uint32_t *out,unsigned count) {
    if (!out || count!=V3D_DRAW_PIXELS || !vibe_v3d_available()) return -1;
    if (!acquire()) return -2;
    int rc=ready&&!failed?draw(x0,y0,x1,y1,x2,y2,color,bg):-1;
    if (!rc) {
        volatile uint32_t *src=draw_surface.pixels;
        for (unsigned i=0;i<count;++i) out[i]=src[i];
    }
    release(); return rc;
}
int vibe_v3d_batch(unsigned side,const uint32_t *triangles,unsigned count,
                   uint32_t background,uint32_t *out,unsigned out_count) {
    if(!v3d_valid_side(side)||!triangles||!out||!count||count>V3D_MAX_TRIANGLES||
       out_count!=side*side||!batch_ready||!vibe_v3d_available()) return -1;
    if(!acquire()) return -2;
    for(unsigned i=0;i<count*7;++i) snapshot[i]=triangles[i];
    int rc=ready&&!failed?draw_batch(side,snapshot,count,background,0):-1;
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
    uint32_t start=hal_get_time_us();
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
    printf("[V3D] batch %ux%u colors=%u/%u bg=%u bad=%u us=%u\n",side,side,ca,cb,cc,bad,hal_get_time_us()-start);
    return bad||!ca||!cb||!cc?-9:0;
}
static int triangle_selftest(uint32_t color) {
    const uint32_t bg=0xff101010u;
    uint32_t start=hal_get_time_us();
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
    printf("[V3D] triangle color=%08x sample=%08x fg=%u bg=%u bad=%u us=%u BFC=%u RFC=%u\n",
           color,p[20*128+20],fg,back,bad,hal_get_time_us()-start,V3D(BFC)&255,V3D(RFC)&255);
    return bad||!fg||!back?-9:0;
}
void vibe_v3d_boot_probe(void) {
    printf("[V3D] Experimental VC4 probe (offscreen, no GLES)\n");
    int rc = enable_qpu();
    printf("[V3D] Enable QPU mailbox rc=%d\n", rc);
    if (rc) return;
    uint32_t id = V3D(IDENT0);
    printf("[V3D] IDENT0=%08x\n", id);
    if (id != 0x02443356u) { printf("[V3D] FAIL unexpected identity\n"); return; }
    uint32_t info = V3D(IDENT1);
    printf("[V3D] IDENT1=%08x IDENT2=%08x slices=%u QPUs/slice=%u\n",
           info, V3D(IDENT2), (info >> 4) & 15u, (info >> 8) & 15u);
    /* Equal RGBA bytes make the check independent of channel ordering. */
    rc = clear_test(0x4a4a4a4au);
    if (!rc) rc = clear_test(0xb7b7b7b7u);
    printf("[V3D] %s (rc=%d)\n", rc ? "FAIL offscreen clear" : "PASS two GPU tile clears, 8192 verified pixels", rc);
    if (rc) return;
    /* VC4's graphics pipeline needs the VPM memory. Linux initializes
     * VPMBASE to zero to reserve no VPM for direct user QPU programs.
     * Only change it after the known-good clear tests and while idle. */
    if (!idle()) { printf("[V3D] FAIL pipeline not idle before VPM init\n"); return; }
    uint32_t old_vpm=V3D(VPMBASE);
    V3D(VPMBASE)=0; barrier();
    printf("[V3D] v0.3 VPMBASE before=%08x after=%08x\n",old_vpm,V3D(VPMBASE));
    if (V3D(VPMBASE)!=0) { printf("[V3D] FAIL VPM init\n"); return; }
    rc=triangle_selftest(0xff656565u);
    if (!rc) rc=triangle_selftest(0xffb3b3b3u);
    ready=!rc; failed=!!rc;
    printf("[V3D] %s (rc=%d)\n", rc?"FAIL triangle; runtime disabled":"PASS two QPU triangles, runtime enabled",rc);
    if(rc) return;
    rc=batch_selftest(128);
    if(!rc) rc=batch_selftest(256);
    batch_ready=!rc;
    printf("[V3D] %s (rc=%d)\n",rc?"FAIL batch; batch disabled":"PASS batch 128/256; runtime enabled",rc);
}
