#ifndef VIBEMACH_VIRTIO_RNG_H
#define VIBEMACH_VIRTIO_RNG_H

#include "dma.h"
#include "virtio-mmio.h"

#define VRNG_BUFFER 64u

struct vrng_dma {
    struct vdesc desc;
    volatile struct { uint16_t flags, idx, ring[1], event; } avail;
    volatile struct { uint16_t flags, idx; struct vused_elem ring[1]; uint16_t event; } used;
    unsigned char bytes[VRNG_BUFFER];
};

struct vrng {
    struct vk_dma_region region;
    struct vrng_dma *queue;
    uintptr_t base;
    uint64_t data_bus, frequency;
    uint16_t completed;
    unsigned failed, pending, available, offset;
    uint64_t started;
};

static inline int vrng_attach(struct vrng *rng, struct vk_dma_pool *pool, uintptr_t base) {
    uint32_t features;
    int result = vmmio_features(base, 0, &features);
    if (result) { vmmio_failed(base); return result; }
    result = vk_dma_alloc(pool, sizeof(struct vrng_dma), &rng->region);
    if (result) { vmmio_failed(base); return result; }

    struct vrng_dma *queue = (struct vrng_dma *)rng->region.cpu;
    uint64_t desc, avail, used;
    if (vk_dma_translate(&rng->region, &queue->desc, sizeof(queue->desc), &desc) ||
        vk_dma_translate(&rng->region, &queue->avail, sizeof(queue->avail), &avail) ||
        vk_dma_translate(&rng->region, &queue->used, sizeof(queue->used), &used) ||
        vk_dma_translate(&rng->region, queue->bytes, sizeof(queue->bytes), &rng->data_bus)) {
        result = -22;
    } else {
        /* Bootstrap reads use a bounded polling path independent of the scheduler. */
        queue->avail.flags = 1;
        result = vmmio_queue(base, 1, desc, avail, used);
    }
    if (result) {
        vmmio_failed(base);
        vk_dma_free(pool, &rng->region);
        return result;
    }
    rng->base = base;
    rng->queue = queue;
    rng->frequency = vmmio_frequency();
    return 0;
}

/* The caller serializes access to this boot entropy source. */
static inline int vrng_read(struct vrng *rng, unsigned char *out, unsigned count) {
    if (!rng->queue || rng->failed) return -5;
    if (!out || !count || count > VRNG_BUFFER) return -22;
    struct vrng_dma *queue = rng->queue;
    while (count) {
        queue->desc = (struct vdesc){rng->data_bus, count, VDESC_WRITE, 0};
        queue->avail.ring[0] = 0;
        vmmio_barrier();
        queue->avail.idx++;
        vmmio_barrier();
        VMMIO(rng->base, 0x50) = 0;
        uint64_t start = vmmio_counter();
        while (queue->used.idx == rng->completed) {
            if (vmmio_counter() - start >= rng->frequency) {
                rng->failed = 1;
                vmmio_failed(rng->base);
                return -110; /* The DMA region stays pinned until reset. */
            }
            asm volatile("yield");
        }
        vmmio_barrier();
        struct vused_elem used = queue->used.ring[0];
        if ((uint16_t)(queue->used.idx - rng->completed) != 1 || used.id ||
            !used.len || used.len > count) {
            rng->failed = 1;
            vmmio_failed(rng->base);
            return -5;
        }
        rng->completed++;
        for (unsigned i = 0; i < used.len; i++) out[i] = queue->bytes[i];
        out += used.len;
        count -= used.len;
    }
    return 0;
}

/* Nonblocking userspace path, serialized under scheduler lock. Never waits
 * for a device while holding the lock. DMA stays pinned on timeout. */
static inline int vrng_nonblock(struct vrng *rng,unsigned char *out,unsigned count){
    if(!rng->queue||rng->failed)return -5;if(!count)return 0;if(count>VRNG_BUFFER)return -22;
    struct vrng_dma *q=rng->queue;
    if(rng->pending){
        if(q->used.idx==rng->completed){if(vmmio_counter()-rng->started<rng->frequency)return -11;rng->failed=1;vmmio_failed(rng->base);return -110;}
        vmmio_barrier();struct vused_elem used=q->used.ring[0];
        if((uint16_t)(q->used.idx-rng->completed)!=1||used.id||!used.len||used.len>VRNG_BUFFER){rng->failed=1;vmmio_failed(rng->base);return -5;}
        rng->completed++;rng->pending=0;rng->available=used.len;rng->offset=0;vmmio_irq_ack(rng->base);
    }
    if(rng->available){if(count>rng->available)count=rng->available;for(unsigned i=0;i<count;i++){out[i]=q->bytes[rng->offset+i];q->bytes[rng->offset+i]=0;}rng->offset+=count;rng->available-=count;return (int)count;}
    q->desc=(struct vdesc){rng->data_bus,VRNG_BUFFER,VDESC_WRITE,0};q->avail.ring[0]=0;
    vmmio_barrier();q->avail.idx++;vmmio_barrier();rng->started=vmmio_counter();rng->pending=1;VMMIO(rng->base,0x50)=0;return -11;
}
static inline int vrng_shutdown(struct vrng *rng, struct vk_dma_pool *pool) {
    if (!rng->queue) return 0;
    if (vmmio_reset(rng->base)) return -5;
    rng->queue = 0;
    return vk_dma_free(pool, &rng->region);
}

#endif
