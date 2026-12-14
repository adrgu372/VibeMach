#include "dma.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static _Alignas(VK_DMA_PAGE_SIZE) unsigned char memory[8 * VK_DMA_PAGE_SIZE];

int main(void) {
    struct vk_dma_pool pool;
    struct vk_dma_region a, b, c;
    uint64_t bus;
    memset(memory, 0x7d, sizeof(memory));
    assert(vk_dma_init(&pool, memory + 1, 0x800000, VK_DMA_PAGE_SIZE) == -22);
    assert(!vk_dma_init(&pool, memory, 0x800000, sizeof(memory)));
    assert(vk_dma_alloc(&pool, 0, &a) == -22);
    assert(!vk_dma_alloc(&pool, 8000, &a) && a.pages == 2);
    assert(!vk_dma_alloc(&pool, 4097, &b) && b.first == 2);
    assert(!vk_dma_alloc(&pool, 4 * VK_DMA_PAGE_SIZE, &c));
    struct vk_dma_region leftover;
    assert(vk_dma_alloc(&pool, 1, &leftover) == -12);
    for (size_t i = 0; i < a.length; i++) assert(!a.cpu[i]);
    assert(!vk_dma_translate(&a, a.cpu + 8, 24, &bus) && bus == 0x800008);
    assert(vk_dma_translate(&a, a.cpu + a.length - 1, 2, &bus) == -22);
    assert(vk_dma_translate(&a, b.cpu, 1, &bus) == -22);

    struct vk_dma_region stale = a;
    assert(!vk_dma_free(&pool, &a) && vk_dma_free(&pool, &stale) == -2);
    assert(!vk_dma_alloc(&pool, 1, &a) && a.first == stale.first && a.generation != stale.generation);
    assert(vk_dma_free(&pool, &stale) == -2);
    assert(!vk_dma_free(&pool, &a) && !vk_dma_free(&pool, &b) && !vk_dma_free(&pool, &c));
    assert(!pool.used && !vk_dma_alloc(&pool, sizeof(memory), &a));
    puts("[HOST] PASS DMA alignment, limits, translation, recycling and stale regions");
    return 0;
}
