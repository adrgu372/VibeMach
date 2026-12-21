/* Mock MMIO device, exercise the actual driver wire layout, completion and timeouts. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#define VIBEMACH_VIRTIO_MMIO_H
#define VDESC_NEXT 1u
#define VDESC_WRITE 2u
struct vdesc {uint64_t addr;uint32_t len;uint16_t flags,next;};
struct vused_elem {uint32_t id,len;};
#define VMMIO(base,off) (*(volatile uint32_t *)((base)+(off)))
static uint64_t now;
static unsigned failures, resets, configured;
static inline void vmmio_barrier(void){}
static inline uint64_t vmmio_counter(void);
static inline uint64_t vmmio_frequency(void){return 1000000;}
static inline int vmmio_config_queue(uintptr_t b,unsigned i,unsigned n,uint64_t d,uint64_t a,uint64_t u){(void)b;assert(i<4&&n==16&&!(d&15)&&!(a&1)&&!(u&3));configured|=1u<<i;return 0;}
static inline int vmmio_features(uintptr_t b,uint32_t a,uint32_t *f){(void)b;(void)a;*f=0;return 0;}
static inline void vmmio_driver_ok(uintptr_t b){(void)b;}
static inline void vmmio_failed(uintptr_t b){(void)b;failures++;}
static inline int vmmio_reset(uintptr_t b){(void)b;resets++;return 0;}
static inline void vmmio_irq_ack(uintptr_t b){(void)b;}
#include "virtio-sound.h"
static struct vs_device s;
static uint32_t regs[128];
static unsigned ctrl_expected, ctrl_reject;
static unsigned char dma_memory[VK_DMA_MAX_PAGES*VK_DMA_PAGE_SIZE] __attribute__((aligned(4096)));
static uint64_t vmmio_counter(void){
 now+=10;
 if(s.dma){struct vs_ring *q=&s.dma->q[0];if(q->used.idx!=q->avail.idx){uint32_t code=s.dma->request[0];unsigned want[]={0x100,0x101,0x102,0x104};assert(ctrl_expected<4&&code==want[ctrl_expected++]);assert(q->desc[0].addr==vs_addr(&s,s.dma->request)&&q->desc[0].flags==VDESC_NEXT);assert(q->desc[1].flags&VDESC_WRITE);if(code==0x100){assert(q->desc[0].len==16&&s.dma->request[2]==1&&s.dma->request[3]==32);s.dma->info=(struct vs_info){.formats=1ull<<5,.rates=1ull<<7,.direction=0,.min_channels=2,.max_channels=2};}if(code==0x101){struct vs_params p;memcpy(&p,s.dma->request,sizeof(p));assert(p.buffer_bytes==VM_AUDIO_BYTES*VS_SLOTS&&p.period_bytes==VM_AUDIO_BYTES&&p.channels==2&&p.format==5&&p.rate==7);}s.dma->response=ctrl_reject?0x8002:VS_OK;q->used.ring[q->used.idx%VS_Q]=(struct vused_elem){0,code==0x100?36:4};q->used.idx++;}}
 return now;
}
static void done(unsigned slot,unsigned status){struct vs_ring *q=&s.dma->q[2];s.dma->slots[slot].status=status;q->used.ring[q->used.idx%VS_Q]=(struct vused_elem){slot*3,8};q->used.idx++;}
int main(void){struct vk_dma_pool pool;assert(!vk_dma_init(&pool,dma_memory,0x100000,sizeof(dma_memory)));regs[0x104/4]=1;assert(!vs_attach(&s,&pool,(uintptr_t)regs));assert(configured==15&&s.ready&&ctrl_expected==4&&s.dma->q[1].avail.idx==16);int16_t pcm[VM_AUDIO_FRAMES*2];for(unsigned j=0;j<VM_AUDIO_FRAMES*2;j++)pcm[j]=(int16_t)(j*31);for(unsigned j=0;j<VS_SLOTS;j++){assert(!vs_submit(&s,pcm));assert(!memcmp(s.dma->slots[j].pcm,pcm,sizeof(pcm)));struct vdesc *d=s.dma->q[2].desc+j*3;assert(d[0].len==4&&d[1].len==VM_AUDIO_BYTES&&d[2].len==8&&d[2].flags==VDESC_WRITE);}
 assert(vs_submit(&s,pcm)==-11);done(2,VS_OK);vs_poll(&s);assert(!(s.busy&4));assert(!vs_submit(&s,pcm));done(0,VS_OK);done(1,VS_OK);done(3,VS_OK);done(2,VS_OK);vs_poll(&s);assert(!s.busy&&s.ready);struct vs_ring *e=&s.dma->q[1];e->used.ring[0]=(struct vused_elem){0,8};e->used.idx=1;vs_poll(&s);assert(e->avail.idx==17&&s.event_done==1);assert(!vs_submit(&s,pcm));now+=2000001;vs_poll(&s);assert(s.failed&&!s.ready&&failures==1);assert(!vs_shutdown(&s,&pool)&&!pool.used&&resets==1);
 memset(&s,0,sizeof(s));ctrl_expected=0;ctrl_reject=1;assert(vs_attach(&s,&pool,(uintptr_t)regs)==-95);assert(!s.ready&&!s.dma&&!pool.used&&resets==2);puts("[AUDIO] PASS mocked MMIO attach, PCM_INFO/PARAMS/PREPARE/START, 4 queued periods, full queue retry, out-of-order completions, event repost, timeout, reset and rejected format");return 0;}
