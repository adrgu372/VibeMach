#ifndef VIBEMACH_DMA_H
#define VIBEMACH_DMA_H

#include <stddef.h>
#include <stdint.h>

#define VK_DMA_PAGE_SIZE 4096u
#define VK_DMA_MAX_PAGES 16u

struct vk_dma_pool {
    unsigned char *cpu;
    uint64_t physical;
    unsigned pages, lock;
    uint32_t used, generation[VK_DMA_MAX_PAGES];
    uint8_t span[VK_DMA_MAX_PAGES];
};

struct vk_dma_region {
    unsigned char *cpu;
    uint64_t physical;
    size_t length;
    unsigned first, pages;
    uint32_t generation;
};

static inline int vk_dma_init(struct vk_dma_pool *pool, void *cpu, uint64_t physical, size_t length) {
    if (!pool || !cpu || (uintptr_t)cpu % VK_DMA_PAGE_SIZE || physical % VK_DMA_PAGE_SIZE ||
        !length || length % VK_DMA_PAGE_SIZE || length > VK_DMA_MAX_PAGES * VK_DMA_PAGE_SIZE ||
        length > UINT64_MAX - physical || length > UINTPTR_MAX - (uintptr_t)cpu) return -22;
    *pool = (struct vk_dma_pool){ .cpu = cpu, .physical = physical,
                                .pages = (unsigned)(length / VK_DMA_PAGE_SIZE) };
    return 0;
}

static inline void vk_dma_lock(struct vk_dma_pool *pool) {
    while (__atomic_exchange_n(&pool->lock, 1, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&pool->lock, __ATOMIC_RELAXED)) {
#if defined(__aarch64__)
            __asm__ volatile("yield");
#endif
        }
    }
}

static inline void vk_dma_unlock(struct vk_dma_pool *pool) {
    __atomic_store_n(&pool->lock, 0, __ATOMIC_RELEASE);
}

static inline int vk_dma_alloc(struct vk_dma_pool *pool, size_t length, struct vk_dma_region *out) {
    if (!out || !length || length > (size_t)pool->pages * VK_DMA_PAGE_SIZE) return -22;
    unsigned pages = (unsigned)((length + VK_DMA_PAGE_SIZE - 1) / VK_DMA_PAGE_SIZE);
    vk_dma_lock(pool);
    for (unsigned first = 0; first <= pool->pages - pages; first++) {
        uint32_t mask = ((UINT32_C(1) << pages) - 1) << first;
        if ((pool->used & mask) || pool->generation[first] == UINT32_MAX) continue;
        pool->used |= mask;
        pool->span[first] = (uint8_t)pages;
        uint32_t generation = ++pool->generation[first];
        vk_dma_unlock(pool);

        size_t off = (size_t)first * VK_DMA_PAGE_SIZE;
        size_t bytes = (size_t)pages * VK_DMA_PAGE_SIZE;
        for (size_t i = 0; i < bytes; i++) pool->cpu[off + i] = 0;
        *out = (struct vk_dma_region){
            .cpu = pool->cpu + off, .physical = pool->physical + off,
            .length = bytes, .first = first, .pages = pages, .generation = generation
        };
        return 0;
    }
    vk_dma_unlock(pool);
    return -12;
}

/* The device owner must quiesce the DMA engine before releasing a region. */
static inline int vk_dma_free(struct vk_dma_pool *pool, struct vk_dma_region *region) {
    if (!region || !region->pages || region->first >= pool->pages ||
        region->pages > pool->pages - region->first) return -22;
    unsigned first = region->first;
    vk_dma_lock(pool);
    if (pool->span[first] != region->pages || pool->generation[first] != region->generation ||
        region->cpu != pool->cpu + (size_t)first * VK_DMA_PAGE_SIZE) {
        vk_dma_unlock(pool);
        return -2;
    }
    uint32_t mask = ((UINT32_C(1) << region->pages) - 1) << first;
    pool->used &= ~mask;
    pool->span[first] = 0;
    vk_dma_unlock(pool);
    *region = (struct vk_dma_region){0};
    return 0;
}

static inline int vk_dma_translate(const struct vk_dma_region *region, const volatile void *ptr,
                                  size_t length, uint64_t *bus) {
    uintptr_t base = (uintptr_t)region->cpu, offset = (uintptr_t)ptr - base;
    if (!bus || !region->cpu || !length || (uintptr_t)ptr < base ||
        offset > region->length || length > region->length - offset) return -22;
    *bus = region->physical + offset;
    return 0;
}

#endif
