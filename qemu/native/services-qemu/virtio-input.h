#ifndef VIBE_VIRTIO_INPUT_H
#define VIBE_VIRTIO_INPUT_H
#include "dma.h"
#include "virtio-mmio.h"
#include "input.h"
#define VI_Q 8u
struct vi_avail {uint16_t flags,idx,ring[VI_Q],event;};
struct vi_used {uint16_t flags,idx;struct vused_elem ring[VI_Q];uint16_t event;};
struct vi_queue {struct vdesc desc[VI_Q] __attribute__((aligned(16)));volatile struct vi_avail avail;volatile struct vi_used used;struct vm_input_event events[VI_Q];};
struct vi_dma {struct vi_queue event,status;};
struct vi_device {struct vk_dma_region region;struct vi_dma *dma;uintptr_t base;uint16_t completed;unsigned failed;};
static inline int vi_config(struct vi_device *d,struct vi_queue *q,unsigned index){uint64_t a,b,c;if(vk_dma_translate(&d->region,q->desc,sizeof(q->desc),&a)||vk_dma_translate(&d->region,&q->avail,sizeof(q->avail),&b)||vk_dma_translate(&d->region,&q->used,sizeof(q->used),&c))return -22;q->avail.flags=1;return vmmio_config_queue(d->base,index,VI_Q,a,b,c);}
static inline int vi_attach(struct vi_device *d,struct vk_dma_pool *pool,uintptr_t base){uint32_t features;int r=vmmio_features(base,0,&features);if(r){vmmio_failed(base);return r;}r=vk_dma_alloc(pool,sizeof(struct vi_dma),&d->region);if(r){vmmio_failed(base);return r;}d->base=base;d->dma=(struct vi_dma*)d->region.cpu;struct vi_queue *q=&d->dma->event;if((r=vi_config(d,q,0))||(r=vi_config(d,&d->dma->status,1)))goto bad;for(unsigned i=0;i<VI_Q;i++){uint64_t bus;if(vk_dma_translate(&d->region,&q->events[i],sizeof(q->events[i]),&bus)){r=-22;goto bad;}q->desc[i]=(struct vdesc){bus,sizeof(q->events[i]),VDESC_WRITE,0};q->avail.ring[i]=(uint16_t)i;}vmmio_barrier();q->avail.idx=VI_Q;vmmio_barrier();vmmio_driver_ok(base);VMMIO(base,0x50)=0;return 0;
 bad:d->failed=1;vmmio_failed(base);if(!vmmio_reset(base)){vk_dma_free(pool,&d->region);d->dma=0;}return r;}
static inline void vi_poll(struct vi_device *d,struct vi_events *events){if(!d->dma||d->failed)return;struct vi_queue *q=&d->dma->event;uint16_t idx=q->used.idx;vmmio_barrier();if((uint16_t)(idx-d->completed)>VI_Q)goto bad;unsigned seen=0;while(d->completed!=idx){struct vused_elem u=q->used.ring[d->completed%VI_Q];if(u.id>=VI_Q||(seen&(1u<<u.id))||u.len!=sizeof(struct vm_input_event))goto bad;seen|=1u<<u.id;vi_put(events,q->events[u.id]);uint16_t at=q->avail.idx;q->avail.ring[at%VI_Q]=(uint16_t)u.id;vmmio_barrier();q->avail.idx=at+1;d->completed++;}if(seen){vmmio_barrier();VMMIO(d->base,0x50)=0;}vmmio_irq_ack(d->base);return;
 bad:d->failed=1;vmmio_failed(d->base);}
static inline int vi_shutdown(struct vi_device *d,struct vk_dma_pool *pool){if(!d->dma)return 0;if(vmmio_reset(d->base))return -5;d->dma=0;return vk_dma_free(pool,&d->region);}
#endif
