/* One private identity-mapped region per QEMU driver. */
#include "../dma.h"
static struct vk_dma_pool pool;
#define VB_DMA(type) static unsigned char pages[(sizeof(type)+4095u)&~4095u] __attribute__((aligned(4096))); \
    _Static_assert(sizeof pages<=VK_DMA_MAX_PAGES*4096u,"DMA capacity"); \
    static int prepare(void){return pool.pages?0:vk_dma_init(&pool,pages,(uintptr_t)pages,sizeof pages);}
