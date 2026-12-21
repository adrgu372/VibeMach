/* SPDX-License-Identifier: GPL-3.0-only
 * VirtIO sound, modern MMIO; fixed playback format, no capture. Bounded
 * control waits only during attach; runtime submits and retires DMA async. */
#ifndef VM_VIRTIO_SOUND_H
#define VM_VIRTIO_SOUND_H
#include "dma.h"
#include "virtio-mmio.h"
#include "abi/audio_calls.h"
#define VS_Q 16u
#define VS_SLOTS 4u
#define VS_OK 0x8000u
struct vs_ring {struct vdesc desc[VS_Q] __attribute__((aligned(16)));volatile struct {uint16_t flags,idx,ring[VS_Q],event;} avail;volatile struct {uint16_t flags,idx;struct vused_elem ring[VS_Q];uint16_t event;} used;};
struct vs_info {uint32_t nid,features;uint64_t formats,rates;uint8_t direction,min_channels,max_channels,padding[5];};
struct vs_params {uint32_t code,stream,buffer_bytes,period_bytes,features;uint8_t channels,format,rate,pad;};
struct vs_slot {uint32_t stream;int16_t pcm[VM_AUDIO_FRAMES*2];volatile uint32_t status,latency;};
struct vs_dma {struct vs_ring q[4];uint32_t request[8];volatile uint32_t response;struct vs_info info;uint32_t events[VS_Q][2];struct vs_slot slots[VS_SLOTS];};
struct vs_device {struct vk_dma_region region;struct vs_dma *dma;uintptr_t base;uint16_t ctrl_done,tx_done,event_done;unsigned stream,busy,ready,failed;uint64_t last_progress;};
_Static_assert(sizeof(struct vs_info)==32,"PCM info wire size");
_Static_assert(sizeof(struct vs_params)==24,"PCM params wire size");
static inline uint64_t vs_addr(struct vs_device *s,const volatile void *p){return s->region.physical+(uintptr_t)p-(uintptr_t)s->region.cpu;}
static inline void vs_notify(struct vs_device *s,unsigned q,unsigned head){struct vs_ring *r=&s->dma->q[q];uint16_t n=r->avail.idx;r->avail.ring[n%VS_Q]=(uint16_t)head;vmmio_barrier();r->avail.idx=n+1;vmmio_barrier();VMMIO(s->base,0x50)=q;}
static inline void vs_fail(struct vs_device *s){s->failed=1;s->ready=0;vmmio_failed(s->base);}
static inline int vs_ctrl(struct vs_device *s,unsigned bytes,int info){struct vs_dma *d=s->dma;struct vs_ring *q=&d->q[0];d->response=0;q->desc[0]=(struct vdesc){vs_addr(s,d->request),bytes,VDESC_NEXT,1};q->desc[1]=(struct vdesc){vs_addr(s,&d->response),4,VDESC_WRITE|(info?VDESC_NEXT:0),2};if(info)q->desc[2]=(struct vdesc){vs_addr(s,&d->info),sizeof(d->info),VDESC_WRITE,0};vs_notify(s,0,0);uint64_t start=vmmio_counter(),limit=vmmio_frequency();while(q->used.idx==s->ctrl_done){if(vmmio_counter()-start>=limit)return -110;}vmmio_barrier();struct vused_elem e=q->used.ring[s->ctrl_done%VS_Q];if((uint16_t)(q->used.idx-s->ctrl_done)!=1||e.id||e.len!=4u+(info?sizeof(d->info):0))return -5;s->ctrl_done++;vmmio_irq_ack(s->base);return d->response==VS_OK?0:-95;}
static inline int vs_ctl_stream(struct vs_device *s,unsigned code){s->dma->request[0]=code;s->dma->request[1]=s->stream;return vs_ctrl(s,8,0);}
static inline int vs_attach(struct vs_device *s,struct vk_dma_pool *pool,uintptr_t base){uint32_t features;int rc=vmmio_features(base,0,&features);if(rc)return rc;unsigned streams=VMMIO(base,0x104);if(!streams||streams>32){vmmio_failed(base);return -95;}rc=vk_dma_alloc(pool,sizeof(struct vs_dma),&s->region);if(rc){vmmio_failed(base);return rc;}s->base=base;s->dma=(struct vs_dma*)s->region.cpu;struct vs_dma *d=s->dma;for(unsigned i=0;i<4;i++){struct vs_ring *q=&d->q[i];q->avail.flags=1;rc=vmmio_config_queue(base,i,VS_Q,vs_addr(s,q->desc),vs_addr(s,&q->avail),vs_addr(s,&q->used));if(rc)goto bad;}for(unsigned i=0;i<VS_Q;i++){d->q[1].desc[i]=(struct vdesc){vs_addr(s,d->events[i]),8,VDESC_WRITE,0};d->q[1].avail.ring[i]=i;}d->q[1].avail.idx=VS_Q;vmmio_barrier();vmmio_driver_ok(base);VMMIO(base,0x50)=1;
 for(s->stream=0;s->stream<streams;s->stream++){d->request[0]=0x100;d->request[1]=s->stream;d->request[2]=1;d->request[3]=sizeof(d->info);if((rc=vs_ctrl(s,16,1)))goto bad;if(d->info.direction==0&&d->info.min_channels<=2&&d->info.max_channels>=2&&(d->info.formats&(1ull<<5))&&(d->info.rates&(1ull<<7)))break;}if(s->stream==streams){rc=-95;goto bad;}
 struct vs_params p={0x101,s->stream,VM_AUDIO_BYTES*VS_SLOTS,VM_AUDIO_BYTES,0,2,5,7,0};const uint8_t *src=(const uint8_t*)&p;for(unsigned i=0;i<sizeof(p);i++)((uint8_t*)d->request)[i]=src[i];if((rc=vs_ctrl(s,sizeof(p),0))||(rc=vs_ctl_stream(s,0x102))||(rc=vs_ctl_stream(s,0x104)))goto bad;s->ready=1;s->last_progress=vmmio_counter();return 0;
 bad:vs_fail(s);if(!vmmio_reset(base)){vk_dma_free(pool,&s->region);s->dma=0;}return rc;}
static inline void vs_poll(struct vs_device *s){if(!s->ready)return;struct vs_ring *q=&s->dma->q[2];uint16_t end=q->used.idx;vmmio_barrier();if((uint16_t)(end-s->tx_done)>VS_SLOTS){vs_fail(s);return;}while(s->tx_done!=end){struct vused_elem e=q->used.ring[s->tx_done%VS_Q];unsigned i=e.id/3;if(e.id%3||i>=VS_SLOTS||!(s->busy&(1u<<i))||e.len!=8||s->dma->slots[i].status!=VS_OK){vs_fail(s);return;}s->busy&=~(1u<<i);s->tx_done++;s->last_progress=vmmio_counter();}if(s->busy&&vmmio_counter()-s->last_progress>2*vmmio_frequency()){vs_fail(s);return;}q=&s->dma->q[1];end=q->used.idx;vmmio_barrier();if((uint16_t)(end-s->event_done)>VS_Q){vs_fail(s);return;}unsigned seen=0;while(s->event_done!=end){struct vused_elem e=q->used.ring[s->event_done%VS_Q];if(e.id>=VS_Q||(seen&(1u<<e.id))||e.len!=8){vs_fail(s);return;}seen|=1u<<e.id;vs_notify(s,1,e.id);s->event_done++;}vmmio_irq_ack(s->base);}
static inline int vs_submit(struct vs_device *s,const int16_t *pcm){if(!s->ready)return s->failed?-5:-19;vs_poll(s);if(!s->ready)return -5;unsigned i;for(i=0;i<VS_SLOTS;i++)if(!(s->busy&(1u<<i)))break;if(i==VS_SLOTS)return -11;struct vs_slot *p=&s->dma->slots[i];p->stream=s->stream;p->status=0;p->latency=0;for(unsigned n=0;n<VM_AUDIO_FRAMES*2;n++)p->pcm[n]=pcm[n];struct vs_ring *q=&s->dma->q[2];unsigned h=i*3;q->desc[h]=(struct vdesc){vs_addr(s,&p->stream),4,VDESC_NEXT,h+1};q->desc[h+1]=(struct vdesc){vs_addr(s,p->pcm),VM_AUDIO_BYTES,VDESC_NEXT,h+2};q->desc[h+2]=(struct vdesc){vs_addr(s,&p->status),8,VDESC_WRITE,0};if(!s->busy)s->last_progress=vmmio_counter();s->busy|=1u<<i;vs_notify(s,2,h);return 0;}
static inline int vs_shutdown(struct vs_device *s,struct vk_dma_pool *pool){if(!s->dma)return 0;if(vmmio_reset(s->base))return -5;s->ready=0;s->dma=0;return vk_dma_free(pool,&s->region);}
#endif
