/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VB_PI_DRIVERS_H
#define VB_PI_DRIVERS_H
#include <stdint.h>
#include "io.h"
#include "../abi/wifi_calls.h"
#define VB_PI_NET 0x50494e31u
#define VB_PI_STORAGE 0x50495331u
#define VB_PI_AUDIO 0x50494131u
#define VB_PI_DISPLAY 0x50494731u
#define VB_PI_INPUT 0x50494931u
#define VB_PI_ENTROPY 0x50495231u
#define VB_PI_DISPLAY_MAX_WIDTH 1920u
#define VB_PI_DISPLAY_MAX_HEIGHT 1080u
enum { VB_PI_USB_IRQ = 17 };
#define VB_PI_HEADER(id, type) { id, 1, 0, sizeof(struct type) }
/* Statically linked trusted driver objects. Version 1: append-only.
 * Existing CPU0 ownership and scheduler locking rules are unchanged.
 * The kernel owns policies, IPC, DHCP/TCP and logical volumes.
 * Drivers own hardware state; no kernel scheduler structures are exported.
 * Input queue calls require the scheduler lock. All buffers are kernel-owned.
 * SD sector callbacks use 512-byte sectors; ctx is reserved for compatibility.
 * Audio submit consumes one VM_AUDIO_FRAMES stereo S16LE block. */
struct vb_pi_net_ops {
    struct vb_header h;
    int (*init)(void);
    void (*shutdown)(void);
    void (*service)(void);
    int (*available)(void);
    int (*link_state)(void);
    void (*set_board_mac)(const uint8_t *);
    void (*get_mac)(uint8_t *);
    int (*send)(const void *,uint32_t);
    int (*receive)(void *,uint32_t);
    int (*scan)(struct vm_wifi_ap *,int);
    int (*connect)(const char *,const char *);
    int (*status)(struct vm_wifi_status *);
    int (*disconnect)(void);
};
struct vb_pi_storage_ops {
    struct vb_header h;
    int (*init)(void);
    uint64_t (*sectors)(void);
    int (*read)(void *,uint64_t,unsigned char *);
    int (*write)(void *,uint64_t,const unsigned char *);
    int (*flush)(void *);
};
struct vb_pi_audio_ops {
    struct vb_header h;
    int (*init)(uint32_t);
    int (*status)(void);
    int (*submit)(const int16_t *);
    void (*cancel)(void);
    void (*service)(void);
    void (*shutdown)(void);
};
struct vb_pi_display_ops {
    struct vb_header h;
    int (*open)(uint64_t,int);
    int (*info)(struct vm_display_info *);
    int (*configure)(unsigned,unsigned,unsigned);
    void (*damage)(unsigned,unsigned,unsigned,unsigned);
    int (*present)(const uint32_t *);
    void (*console_char)(unsigned char);
    void (*console_service)(int);
    int (*gpu_color)(uint32_t *);
    void (*gpu_service)(void);
    int (*probe_v3d)(uintptr_t,uintptr_t);
    uint32_t (*dma_channels)(void);
    int (*board_mac)(uint8_t *);
    int (*console_cursor_keys)(void);
};
struct vb_pi_input_ops {
    struct vb_header h;
    int (*start)(void);
    void (*stop)(void);
    void (*service)(void);
    void (*collect)(int);
    void (*clear)(void);
    int (*get)(struct vm_input_event *);
    void (*info)(struct vm_input_info *);
    int (*irq)(void);
    int (*console_pending)(void);
    int (*getchar)(void);
};
struct vb_pi_entropy_ops {
    struct vb_header h;
    void (*init)(void);
    int (*read)(unsigned char *,unsigned);
};
extern const struct vb_pi_net_ops vb_pi_net;
extern const struct vb_pi_storage_ops vb_pi_storage;
extern const struct vb_pi_audio_ops vb_pi_audio;
extern const struct vb_pi_display_ops vb_pi_display;
extern const struct vb_pi_input_ops vb_pi_input;
extern const struct vb_pi_entropy_ops vb_pi_entropy;
/* Kernel host callback for USB console ownership, under scheduler lock. */
int vb_pi_console_input_enabled(void);
#define VB_PI_VALID(t,id) ((t).h.magic==(id) && (t).h.major==1 && (t).h.bytes>=sizeof(t))
static inline int vb_pi_drivers_valid(void){
    const struct vb_pi_net_ops *n=&vb_pi_net;
    const struct vb_pi_storage_ops *s=&vb_pi_storage;
    const struct vb_pi_audio_ops *a=&vb_pi_audio;
    const struct vb_pi_display_ops *d=&vb_pi_display;
    const struct vb_pi_input_ops *i=&vb_pi_input;
    const struct vb_pi_entropy_ops *r=&vb_pi_entropy;
    return VB_PI_VALID(*n,VB_PI_NET) && n->init && n->shutdown && n->service && n->available && n->link_state
        && n->set_board_mac && n->get_mac && n->send && n->receive && n->scan && n->connect && n->status && n->disconnect
        && VB_PI_VALID(*s,VB_PI_STORAGE) && s->init && s->sectors && s->read && s->write && s->flush
        && VB_PI_VALID(*a,VB_PI_AUDIO) && a->init && a->status && a->submit && a->cancel && a->service && a->shutdown
        && VB_PI_VALID(*d,VB_PI_DISPLAY) && d->open && d->info && d->configure && d->damage && d->present
        && d->console_char && d->console_service && d->gpu_color && d->gpu_service && d->probe_v3d && d->dma_channels && d->board_mac && d->console_cursor_keys
        && VB_PI_VALID(*i,VB_PI_INPUT) && i->start && i->stop && i->service && i->collect && i->clear && i->get
        && i->info && i->irq && i->console_pending && i->getchar
        && VB_PI_VALID(*r,VB_PI_ENTROPY) && r->init && r->read;
}
#undef VB_PI_VALID
#endif
