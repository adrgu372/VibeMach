#ifndef VB_DRIVERS_H
#define VB_DRIVERS_H
#include "io.h"
#include "../block.h"
#include "../abi/audio_calls.h"
#define VB_NET 0x56424e31u
#define VB_AUDIO 0x56424131u
#define VB_BLOCK 0x56425331u
#define VB_SLOTS 8u
/* RX buffer valid only during callback. NULL signals a malformed header. */
typedef void (*vb_rx)(const uint8_t *,unsigned);
struct vb_net_ops {
    struct vb_header h;
    int (*probe)(uintptr_t);
    int (*attach)(uintptr_t,uint8_t *);
    int (*shutdown)(void);
    int (*online)(void);
    int (*send)(void *,const uint8_t *,unsigned);
    int (*poll)(vb_rx);
};
struct vb_audio_ops {
    struct vb_header h;
    int (*probe)(uintptr_t);
    int (*attach)(uintptr_t);
    int (*shutdown)(void);
    int (*status)(void);
    void (*poll)(void);
    int (*submit)(const int16_t *,unsigned);
};
typedef int (*vb_wait)(bio_id,unsigned char *);
struct vb_storage_ops {
    struct vb_header h;
    int (*probe)(uintptr_t);
    int (*attach)(struct blockdev *,uintptr_t,unsigned);
    void (*shutdown)(void);
    unsigned (*online)(void);
    unsigned (*irq)(void);
    void (*service)(int);
    void (*notify)(void);
    unsigned (*pending)(void);
    unsigned (*interrupts)(void);
    void (*set_wait)(vb_wait);
};
extern const struct vb_net_ops vb_net;
extern const struct vb_audio_ops vb_audio;
extern const struct vb_storage_ops vb_storage;
#define VB_CHECK(o,id) ((o) && (o)->h.magic==(id) && (o)->h.major==1 && (o)->h.bytes>=sizeof(*(o)) && (o)->probe && (o)->attach && (o)->shutdown)
static inline int vb_drivers_valid(const struct vb_net_ops *n,const struct vb_audio_ops *a,const struct vb_storage_ops *s){
    return VB_CHECK(n,VB_NET) && n->online && n->send && n->poll
        && VB_CHECK(a,VB_AUDIO) && a->status && a->poll && a->submit
        && VB_CHECK(s,VB_BLOCK) && s->online && s->irq && s->service
        && s->notify && s->pending && s->interrupts && s->set_wait;
}
#undef VB_CHECK
#if defined(VM_BIO_TEST) || defined(VM_IO_CANCEL_TEST)
void vb_defer(unsigned);
unsigned vb_deferred(void);
void vb_resume(void);
int vb_sync(enum bio_op,uint64_t,unsigned char *,const unsigned char *);
#endif
#endif
