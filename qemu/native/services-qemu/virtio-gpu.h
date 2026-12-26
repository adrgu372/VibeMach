#ifndef VIBE_VIRTIO_GPU_H
#define VIBE_VIRTIO_GPU_H
#include "dma.h"
#include "virtio-mmio.h"
#include "gpu-wire.h"
struct vg_avail {uint16_t flags,idx,ring[2],event;};
struct vg_used {uint16_t flags,idx;struct vused_elem ring[2];uint16_t event;};
struct vg_queue {struct vdesc desc[2] __attribute__((aligned(16)));volatile struct vg_avail avail;volatile struct vg_used used;};
struct vg_dma {struct vg_queue ctrl,cursor;uint8_t request[64] __attribute__((aligned(8)));struct vg_header response;};
struct vg_device {struct vk_dma_region region;struct vg_dma *dma;uintptr_t base;uint64_t frequency,started,fence;uint16_t completed;unsigned pending,failed,ready,present_stage,present_ack,width,height;struct vg_rect dirty,inflight;uint64_t transfer_bytes,transfer_frames;};
static inline int vg_queue_config(struct vg_device *g,struct vg_queue *q,unsigned index){uint64_t d,a,u;if(vk_dma_translate(&g->region,q->desc,sizeof(q->desc),&d)||vk_dma_translate(&g->region,&q->avail,sizeof(q->avail),&a)||vk_dma_translate(&g->region,&q->used,sizeof(q->used),&u))return -22;q->avail.flags=1;return vmmio_config_queue(g->base,index,2,d,a,u);}
static inline void vg_fail(struct vg_device *g){g->failed=1;vmmio_failed(g->base);}
static inline int vg_submit(struct vg_device *g,const void *request,unsigned size){if(!g->dma||g->failed)return -5;if(g->pending)return -11;if(size<sizeof(struct vg_header)||size>sizeof(g->dma->request))return -22;struct vg_dma *d=g->dma;struct vg_queue *q=&d->ctrl;for(unsigned i=0;i<size;i++)d->request[i]=((const uint8_t*)request)[i];struct vg_header *h=(struct vg_header*)d->request;h->flags=VG_FLAG_FENCE;h->fence=++g->fence;d->response=(struct vg_header){0};uint64_t req,resp;if(vk_dma_translate(&g->region,d->request,size,&req)||vk_dma_translate(&g->region,&d->response,sizeof(d->response),&resp))return -22;
 q->desc[0]=(struct vdesc){req,size,VDESC_NEXT,1};q->desc[1]=(struct vdesc){resp,sizeof(d->response),VDESC_WRITE,0};uint16_t at=q->avail.idx;q->avail.ring[at%2]=0;vmmio_barrier();q->avail.idx=at+1;vmmio_barrier();g->pending=1;g->started=vmmio_counter();VMMIO(g->base,0x50)=0;return 0;}
static inline int vg_poll(struct vg_device *g){if(g->failed)return -5;if(!g->pending)return 0;struct vg_dma *d=g->dma;struct vg_queue *q=&d->ctrl;if(q->used.idx==g->completed){if(vmmio_counter()-g->started<g->frequency)return -11;vg_fail(g);return -110;}vmmio_barrier();struct vused_elem u=q->used.ring[g->completed%2];if((uint16_t)(q->used.idx-g->completed)!=1||u.id||u.len!=sizeof(d->response)||d->response.type!=VG_OK||!(d->response.flags&VG_FLAG_FENCE)||d->response.fence!=g->fence){vg_fail(g);return -5;}g->completed++;g->pending=0;vmmio_irq_ack(g->base);return 0;}
static inline int vg_boot_command(struct vg_device *g,const void *req,unsigned n){int r=vg_submit(g,req,n);if(r)return r;do{r=vg_poll(g);if(r==-11)asm volatile("yield");}while(r==-11);return r;}
static inline int vg_attach(struct vg_device *g,struct vk_dma_pool *pool,uintptr_t base,uint64_t fb,unsigned width,unsigned height){if(!width||!height||width>VG_WIDTH||height>VG_HEIGHT)return -22;g->width=width;g->height=height;uint32_t features;int r=vmmio_features(base,0,&features);if(r){vmmio_failed(base);return r;}if(!VMMIO(base,0x108)){vmmio_failed(base);return -19;}if((fb&4095)||fb>UINT64_MAX-(uint64_t)width*height*4){vmmio_failed(base);return -22;}r=vk_dma_alloc(pool,sizeof(struct vg_dma),&g->region);if(r){vmmio_failed(base);return r;}g->base=base;g->dma=(struct vg_dma*)g->region.cpu;g->frequency=vmmio_frequency();if((r=vg_queue_config(g,&g->dma->ctrl,0))||(r=vg_queue_config(g,&g->dma->cursor,1)))goto bad;vmmio_driver_ok(base);
 struct vg_create create={.h=vg_hdr(VG_CREATE),.resource=VG_RESOURCE,.format=2,.width=width,.height=height};if((r=vg_boot_command(g,&create,sizeof(create))))goto bad;
 struct vg_backing backing={.h=vg_hdr(VG_BACKING),.resource=VG_RESOURCE,.count=1,.addr=fb,.length=width*height*4};if((r=vg_boot_command(g,&backing,sizeof(backing))))goto bad;
 struct vg_scanout scanout={.h=vg_hdr(VG_SCANOUT),.rect={0,0,width,height},.resource=VG_RESOURCE};if((r=vg_boot_command(g,&scanout,sizeof(scanout))))goto bad;
 g->ready=1;return 0;
 bad:vg_fail(g);if(!vmmio_reset(base)){vk_dma_free(pool,&g->region);g->dma=0;}return r;}
/* Present is an asynchronous transfer followed by a resource flush. The
 * framebuffer may not be changed until the transfer/flush fence is retired. */
static inline void vg_damage(struct vg_device *g,struct vg_rect r){g->dirty=vg_union(g->dirty,r);}
static inline int vg_start_present(struct vg_device *g){
 if(!g->ready||g->failed)return -19;if(g->pending||g->present_stage)return -11;
 if(!vg_rect_valid(g->dirty))return 0;
 struct vg_transfer t=vg_transfer_rect(g->dirty);t.offset=((uint64_t)g->dirty.y*g->width+g->dirty.x)*4;int r=vg_submit(g,&t,sizeof(t));
 if(!r){g->inflight=g->dirty;g->dirty=(struct vg_rect){0};g->present_stage=1;g->present_ack=0;g->transfer_bytes+=vg_rect_bytes(g->inflight);g->transfer_frames++;}return r;
}
static inline void vg_service(struct vg_device *g){if(!g->present_stage||g->failed)return;int r=vg_poll(g);if(r)return;if(g->present_stage==1){struct vg_flush f=vg_flush_rect(g->inflight);if(vg_submit(g,&f,sizeof(f))){vg_fail(g);return;}g->present_stage=2;}else{g->present_stage=0;g->present_ack=1;g->inflight=(struct vg_rect){0};}}
static inline int vg_present(struct vg_device *g){if(!g->ready||g->failed)return -5;vg_service(g);if(g->failed)return -5;if(g->present_ack){g->present_ack=0;return 0;}if(g->present_stage)return -11;if(!vg_rect_valid(g->dirty))return 0;int r=vg_start_present(g);return r?r:-11;}
static inline int vg_shutdown(struct vg_device *g,struct vk_dma_pool *pool){if(!g->dma)return 0;if(vmmio_reset(g->base))return -5;g->ready=0;g->dma=0;return vk_dma_free(pool,&g->region);}
#endif
