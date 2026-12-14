#ifndef VM_VIRTIO_H
#define VM_VIRTIO_H
#include "block.h"
#include "dma.h"
#include "virtio-mmio.h"

#define VQ_N 32u
#define VIO_SLOTS 8u

struct vavail { uint16_t flags, idx, ring[VQ_N], event; };
struct vused { uint16_t flags, idx; struct vused_elem ring[VQ_N]; uint16_t event; };
struct vrequest { uint32_t type, reserved; uint64_t sector; };
enum vio_state { VIO_FREE, VIO_INFLIGHT, VIO_COMPLETE, VIO_ABANDONED };

struct vio_slot {
    struct vrequest request;
    unsigned char data[BLOCK_SECTOR_SIZE];
    volatile unsigned char device_status;
    enum vio_state state;
    uint32_t generation;
    uint64_t started;
    int result;
    bio_callback callback;
    void *context;
};

struct vio_dma_storage {
    struct vdesc desc[VQ_N] __attribute__((aligned(16)));
    volatile struct vavail avail;
    volatile struct vused used;
    struct vio_slot slots[VIO_SLOTS] __attribute__((aligned(64)));
};

static struct vk_dma_region vio_region;
static struct vio_dma_storage *vio_dma;
static uintptr_t vio;
static uint64_t vio_sectors, vio_frequency;
static uint16_t vio_last_used, vio_avail_idx;
static unsigned vio_inflight, vio_online, vio_writable, vio_dead, vio_lock_word, vio_irq;
static unsigned vio_interrupts;
#if defined(VM_BIO_TEST) || defined(VM_IO_CANCEL_TEST)
static unsigned vio_test_defer_notify;
#endif
#define VREG(off) VMMIO(vio, (off))
#define vio_barrier vmmio_barrier
#define vio_now vmmio_counter

/* Submission, IRQ acknowledgement and slot lifetimes share this lock.
 * Local IRQs remain masked in the kernel trap and dispatcher paths. */
static void vio_lock(void) {
    while (__atomic_exchange_n(&vio_lock_word, 1, __ATOMIC_ACQUIRE))
        asm volatile("yield");
}

static void vio_unlock(void) {
    __atomic_store_n(&vio_lock_word, 0, __ATOMIC_RELEASE);
}

/* All components are members of the allocated DMA region. */
static uint64_t vio_bus(const volatile void *ptr) {
    return vio_region.physical + ((uintptr_t)ptr - (uintptr_t)vio_region.cpu);
}

static unsigned vio_irq_id(void) {
    return vio_irq;
}

static bio_id vio_id(unsigned index) {
    return (bio_id)vio_dma->slots[index].generation * VIO_SLOTS + index;
}

static struct vio_slot *vio_find(bio_id id) {
    struct vio_slot *slot = &vio_dma->slots[id % VIO_SLOTS];
    if (slot->state == VIO_FREE || id / VIO_SLOTS != slot->generation) return 0;
    return slot;
}

/* No descriptors or bounce buffers are reused after a transport failure.
 * FAILED does not by itself establish that the device stopped DMA. */
static int vio_fail(struct vio_slot *expired) {
    vio_dead = 1;
    vmmio_failed(vio);
    for (unsigned i = 0; i < VIO_SLOTS; i++) {
        struct vio_slot *slot = &vio_dma->slots[i];
        if (slot->state == VIO_INFLIGHT) {
            slot->result = slot == expired ? -110 : -5;
            slot->state = VIO_COMPLETE;
        }
    }
    return -5;
}

static int vio_submit(void *ctx, const struct bio *bio, bio_id *id) {
    (void)ctx;
    if (!bio || !id || (unsigned)bio->op > BIO_FLUSH ||
        (bio->op == BIO_WRITE && !bio->data)) return -22;
    if (bio->op != BIO_FLUSH && bio->sector >= vio_sectors) return -22;
    if (bio->op != BIO_READ && !vio_writable) return -30;

    vio_lock();
    if (vio_dead) { vio_unlock(); return -5; }
    /* A flush is exclusive. Prior writes must have entered the used ring
     * before it is submitted, and later work waits until it completes. */
    unsigned index = VIO_SLOTS;
    for (unsigned i = 0; i < VIO_SLOTS; i++) {
        struct vio_slot *slot = &vio_dma->slots[i];
        if ((slot->state == VIO_INFLIGHT || slot->state == VIO_ABANDONED) &&
            slot->request.type == 4) { vio_unlock(); return -11; }
        if (index == VIO_SLOTS && slot->state == VIO_FREE &&
            slot->generation != UINT32_MAX) index = i;
    }
    if (index == VIO_SLOTS || (bio->op == BIO_FLUSH && vio_inflight)) {
        vio_unlock();
        return -11;
    }

    struct vio_slot *slot = &vio_dma->slots[index];
    const unsigned head = index * 3;
    unsigned type = bio->op == BIO_FLUSH ? 4u : (unsigned)bio->op;
    slot->request = (struct vrequest){ type, 0, type == 4 ? 0 : bio->sector };
    slot->device_status = 0xff;
    slot->callback = bio->complete;
    slot->context = bio->context;
    slot->generation++;
    slot->started = vio_now();
    slot->state = VIO_INFLIGHT;
    vio_inflight++;
    vio_dma->desc[head] = (struct vdesc){
        vio_bus(&slot->request), sizeof(slot->request), VDESC_NEXT, head + 1
    };
    if (type != 4) {
        if (bio->op == BIO_WRITE)
            for (unsigned j = 0; j < BLOCK_SECTOR_SIZE; j++) slot->data[j] = bio->data[j];
        unsigned flags = VDESC_NEXT | (bio->op == BIO_READ ? VDESC_WRITE : 0);
        vio_dma->desc[head + 1] = (struct vdesc){
            vio_bus(slot->data), BLOCK_SECTOR_SIZE, flags, head + 2
        };
    }
    vio_dma->desc[head + (type == 4 ? 1 : 2)] = (struct vdesc){
        vio_bus(&slot->device_status), 1, VDESC_WRITE, 0
    };
    vio_dma->avail.ring[vio_avail_idx % VQ_N] = (uint16_t)head;
    vio_barrier();
    vio_dma->avail.idx = ++vio_avail_idx;
    vio_barrier();
#if defined(VM_BIO_TEST) || defined(VM_IO_CANCEL_TEST)
    if (!vio_test_defer_notify)
#endif
        VREG(0x50) = 0;
    *id = vio_id(index);
    vio_unlock();
    return 0;
}

static void vio_drain(void) {
    if (vio_dead) return;
    uint16_t used = vio_dma->used.idx;
    vio_barrier();
    if ((uint16_t)(used - vio_last_used) > vio_inflight) { vio_fail(0); return; }
    while (vio_last_used != used) {
        uint32_t head = vio_dma->used.ring[vio_last_used % VQ_N].id;
        uint32_t length = vio_dma->used.ring[vio_last_used % VQ_N].len;
        if (head % 3 || head / 3 >= VIO_SLOTS) { vio_fail(0); return; }
        struct vio_slot *slot = &vio_dma->slots[head / 3];
        unsigned status = slot->device_status;
        unsigned capacity = slot->request.type == 0 ? BLOCK_SECTOR_SIZE + 1 : 1;
        if ((slot->state != VIO_INFLIGHT && slot->state != VIO_ABANDONED) ||
            !length || length > capacity || (!status && length != capacity) || status > 2) {
            vio_fail(0);
            return;
        }
        slot->result = status == 2 ? -95 : status ? -5 : 0;
        slot->state = slot->state == VIO_ABANDONED ? VIO_FREE : VIO_COMPLETE;
        vio_inflight--;
        vio_last_used++;
    }
    uint64_t now = vio_now();
    for (unsigned i = 0; i < VIO_SLOTS; i++) {
        struct vio_slot *slot = &vio_dma->slots[i];
        if ((slot->state == VIO_INFLIGHT || slot->state == VIO_ABANDONED) &&
            now - slot->started >= vio_frequency) { vio_fail(slot); return; }
    }
}

static void vio_service(int irq) {
    vio_lock();
    if (irq && vmmio_irq_ack(vio)) vio_interrupts++;
    vio_drain();
    vio_unlock();
}

static int vio_reap(void *ctx, bio_id id, unsigned char *out) {
    (void)ctx;
    vio_lock();
    struct vio_slot *slot = vio_find(id);
    int result = -2;
    if (slot && slot->state != VIO_ABANDONED) {
        result = -11;
        if (slot->state == VIO_COMPLETE && !slot->callback) {
            result = slot->result;
            if (!result && slot->request.type == 0 && out)
                for (unsigned j = 0; j < BLOCK_SECTOR_SIZE; j++) out[j] = slot->data[j];
            slot->state = VIO_FREE;
        }
    }
    vio_unlock();
    return result;
}

static int vio_abandon(void *ctx, bio_id id) {
    (void)ctx;
    vio_lock();
    struct vio_slot *slot = vio_find(id);
    if (!slot || slot->state == VIO_ABANDONED) { vio_unlock(); return -2; }
    slot->callback = 0;
    slot->state = slot->state == VIO_INFLIGHT ? VIO_ABANDONED : VIO_FREE;
    vio_unlock();
    return 0;
}

/* Called from a deferred context rather than the IRQ handler. Callback
 * contexts must remain valid while a notification may already be executing. */
static void vio_notify(void) {
    for (unsigned i = 0; i < VIO_SLOTS; i++) {
        vio_lock();
        struct vio_slot *slot = &vio_dma->slots[i];
        bio_callback callback = slot->state == VIO_COMPLETE ? slot->callback : 0;
        bio_id id = vio_id(i);
        int result = slot->result;
        void *context = slot->context;
        if (callback) slot->callback = 0;
        vio_unlock();
        if (callback) callback(id, result, context);
    }
}

static const struct block_async vio_async = { vio_submit, vio_reap, vio_abandon };
static int (*vio_wait_result)(bio_id id, unsigned char *out);

/* The serialized filesystem retains a synchronous API. After bring-up it
 * supplies a wait policy that parks the worker while the device owns the BIO. */
static int vio_sync(enum bio_op op, uint64_t sector, unsigned char *out,
                    const unsigned char *in) {
    struct bio bio = { .op = op, .sector = sector, .data = in };
    bio_id id;
    int result = vio_submit(0, &bio, &id);
    if (result) return result;
    if (vio_wait_result) return vio_wait_result(id, out);
    do {
        vio_service(0);
        result = vio_reap(0, id, out);
        if (result == -11) asm volatile("yield");
    } while (result == -11);
    return result;
}

static int vio_read(void *ctx, uint64_t sector, unsigned char *out) {
    (void)ctx;
    return vio_sync(BIO_READ, sector, out, 0);
}

static int vio_write(void *ctx, uint64_t sector, const unsigned char *in) {
    (void)ctx;
    return vio_sync(BIO_WRITE, sector, 0, in);
}

static int vio_flush(void *ctx) {
    (void)ctx;
    return vio_sync(BIO_FLUSH, 0, 0, 0);
}

static int vio_probe(uintptr_t base) {
    return vmmio_probe(base, 2);
}

static int vio_init(struct blockdev *dev, struct vk_dma_pool *pool, uintptr_t base, unsigned irq) {
    if (vio_online) return -16;
    vio = base;
    vio_irq = irq;
    uint32_t features;
    int result = vmmio_features(base, (1u << 5) | (1u << 9), &features);
    if (result) { vmmio_failed(base); return result; }
    result = vk_dma_alloc(pool, sizeof(struct vio_dma_storage), &vio_region);
    if (result) { vmmio_failed(base); return result; }
    vio_dma = (struct vio_dma_storage *)vio_region.cpu;
    vio_frequency = vmmio_frequency();
    result = vmmio_queue(base, VQ_N, vio_bus(vio_dma->desc), vio_bus(&vio_dma->avail), vio_bus(&vio_dma->used));
    if (result) {
        vmmio_failed(base);
        vk_dma_free(pool, &vio_region);
        vio_dma = 0;
        return result;
    }

    uint32_t generation, low, high;
    unsigned retry = 0;
    do {
        generation = VREG(0xfc);
        vio_barrier();
        low = VREG(0x100);
        high = VREG(0x104);
        vio_barrier();
        if (++retry > 8) return vio_fail(0);
    } while (generation != VREG(0xfc));
    vio_sectors = ((uint64_t)high << 32) | low;
    if (!vio_sectors) return vio_fail(0);
    vio_writable = !(features & (1u << 5)) && (features & (1u << 9));
    *dev = (struct blockdev){
        .sectors = vio_sectors, .read_sector = vio_read, .async = &vio_async
    };
    if (vio_writable) {
        dev->write_sector = vio_write;
        dev->flush = vio_flush;
    }
    __atomic_store_n(&vio_online, 1, __ATOMIC_RELEASE);
    return 0;
}
static void vio_shutdown(struct vk_dma_pool *pool) {
    vio_lock();
    if (!vio_inflight && !vmmio_reset(vio)) {
        vk_dma_free(pool, &vio_region);
        vio_dma = 0;
    }
    __atomic_store_n(&vio_online, 0, __ATOMIC_RELEASE);
    vio_unlock();
}

#endif
