/* Host simulation, no hardware claims. */
#define V3D_HOST_TEST 1
#define V3D_DIAG_SINGLE_CORE 1
#include "v3d.c"
#include <assert.h>
#include <stdio.h>
static uint32_t regs[1024],clock_us;
static uint32_t dma(void *ctx,const void *p,size_t n){(void)ctx;(void)n;return p==surface.pixels?0xc0100000u:p==cl?0xc0200000u:0;}
static void cache(void *ctx,const void *p,size_t n){(void)ctx;(void)p;(void)n;}
static uint32_t tick(void *ctx){(void)ctx;return clock_us;}
static void start(void){platform=(struct v3d_platform){.registers=regs,.dma_address=dma,.dma_clean=cache,.dma_invalidate=cache,.time_us=tick};ready=1;failed=busy=clear_pending=0;regs[CT1CS/4]=0;regs[PCS/4]=0;}
static uint32_t out[4096];
int main(void){start();assert(!v3d_clear_begin(0xff123456));assert(v3d_clear_begin(0)==-2);assert(v3d_clear_poll(out,4096)==0);assert(out[0]==0);for(unsigned i=0;i<4096;i++)surface.pixels[i]=0xff123456;regs[RFC/4]++;assert(v3d_clear_poll(out,4096)==1);for(unsigned i=0;i<4096;i++)assert(out[i]==0xff123456);assert(!busy);
 assert(!v3d_clear_begin(0xff123456));clock_us+=200001;assert(v3d_clear_poll(out,4096)<0);assert(!v3d_available()&&v3d_clear_begin(0)<0);
 start();assert(!v3d_clear_begin(0xff123456));surface.after[0]=0;for(unsigned i=0;i<4096;i++)surface.pixels[i]=0xff123456;regs[RFC/4]++;assert(v3d_clear_poll(out,4096)<0&&!v3d_available());puts("PASS V3D asynchronous clear mock: pending, exclusive submission, completed pixels, timeout and guard fence");}
