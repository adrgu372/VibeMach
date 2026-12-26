#ifndef VB_IO_H
#define VB_IO_H
#include "../abi/display_calls.h"
#define VB_GPU 0x56424731u
#define VB_INPUT 0x56424931u
struct vb_header { uint32_t magic; uint16_t major, minor; uint32_t bytes; };
struct vb_frame {
    uint32_t width,height,busy,present_ack;
    uint64_t transfer_frames,transfer_bytes;
};
struct vb_display_ops {
    struct vb_header h;
    int (*probe)(uintptr_t);
    int (*attach)(uintptr_t,uint64_t,uint32_t,uint32_t);
    int (*shutdown)(void);
    void (*service)(void);
    int (*status)(struct vb_frame *);
    void (*reset)(void);
    int (*present)(void);
    void (*damage)(uint32_t,uint32_t,uint32_t,uint32_t);
};
struct vb_input_ops {
    struct vb_header h;
    int (*probe)(uintptr_t);
    int (*attach)(uintptr_t);
    int (*shutdown)(uintptr_t);
    void (*poll)(void);
    void (*clear)(void);
    void (*info)(struct vm_input_info *);
    int (*get)(struct vm_input_event *);
};
extern const struct vb_display_ops vb_display;
extern const struct vb_input_ops vb_input;
static inline int vb_io_valid(const struct vb_display_ops *d,const struct vb_input_ops *i){
    return d && d->h.magic==VB_GPU && d->h.major==1 && d->h.bytes>=sizeof(*d)
        && d->probe && d->attach && d->shutdown && d->service && d->status
        && d->reset && d->present && d->damage
        && i && i->h.magic==VB_INPUT && i->h.major==1 && i->h.bytes>=sizeof(*i)
        && i->probe && i->attach && i->shutdown && i->poll && i->clear && i->info && i->get;
}
#endif
