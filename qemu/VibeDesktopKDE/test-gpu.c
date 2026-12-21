/* Exercise the actual GPU driver with a deterministic VirtIO queue mock. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define VIBEMACH_VIRTIO_MMIO_H
#define VDESC_NEXT 1u
#define VDESC_WRITE 2u
struct vdesc {uint64_t addr;uint32_t len;uint16_t flags,next;};
struct vused_elem {uint32_t id,len;};
#define VMMIO(base,off) (*(volatile uint32_t *)((base)+(off)))
static inline void vmmio_barrier(void){}
static inline uint64_t vmmio_counter(void){return 1;}
static inline uint64_t vmmio_frequency(void){return 1000000;}
static inline int vmmio_config_queue(uintptr_t b,unsigned i,unsigned n,uint64_t d,uint64_t a,uint64_t u){(void)b;(void)i;(void)n;(void)d;(void)a;(void)u;return 0;}
static inline int vmmio_features(uintptr_t b,uint32_t a,uint32_t *f){(void)b;(void)a;*f=0;return 0;}
static inline void vmmio_driver_ok(uintptr_t b){(void)b;}
static inline void vmmio_failed(uintptr_t b){(void)b;}
static inline int vmmio_reset(uintptr_t b){(void)b;return 0;}
static inline void vmmio_irq_ack(uintptr_t b){(void)b;}
#include "../native/services-qemu/virtio-gpu.h"
static struct vg_dma dma;
static uint32_t registers[128];
static uint32_t guest[VG_WIDTH*VG_HEIGHT],host[VG_WIDTH*VG_HEIGHT];
static struct vg_device g={.dma=&dma,.frequency=1000000,.ready=1};
static void eq(struct vg_rect a,struct vg_rect b){assert(a.x==b.x&&a.y==b.y&&a.w==b.w&&a.h==b.h);}
static void complete(void){
 struct vg_queue *q=&dma.ctrl;assert(g.pending);
 dma.response=(struct vg_header){.type=VG_OK,.flags=VG_FLAG_FENCE,.fence=g.fence};
 q->used.ring[g.completed%2]=(struct vused_elem){0,sizeof(dma.response)};q->used.idx=(uint16_t)(g.completed+1);
}
static void transfer(struct vg_rect expected){
 struct vg_transfer t;memcpy(&t,dma.request,sizeof(t));assert(t.h.type==VG_TRANSFER&&t.h.flags==VG_FLAG_FENCE&&t.resource==VG_RESOURCE);eq(t.rect,expected);assert(t.offset==vg_offset(expected));assert(t.offset+(uint64_t)(t.rect.h-1)*VG_WIDTH*4+t.rect.w*4<=VG_BYTES);
 /* QEMU 2D copy: source offset + full resource stride per row. */
 for(unsigned y=0;y<t.rect.h;y++)memcpy(host+(t.rect.y+y)*VG_WIDTH+t.rect.x,(uint8_t*)guest+t.offset+(uint64_t)y*VG_WIDTH*4,t.rect.w*4);
 complete();vg_service(&g);assert(g.present_stage==2&&g.pending);
 struct vg_flush f;memcpy(&f,dma.request,sizeof(f));assert(f.h.type==VG_FLUSH&&f.resource==VG_RESOURCE);eq(f.rect,expected);
 complete();vg_service(&g);assert(!g.present_stage&&!g.pending&&g.present_ack);assert(!vg_present(&g));assert(!g.present_ack&&!g.pending);
}
int main(void){
 g.base=(uintptr_t)registers;g.region=(struct vk_dma_region){.cpu=(uint8_t*)&dma,.physical=0x100000,.length=sizeof(dma)};
 assert(!vg_present(&g)&&!g.pending);assert(!vg_rect_valid((struct vg_rect){VG_WIDTH-1,0,2,1}));assert(!vg_rect_valid((struct vg_rect){0,0,0,1}));
 for(unsigned i=0;i<VG_WIDTH*VG_HEIGHT;i++)guest[i]=0x12345678u+i;
 vg_damage(&g,vg_full());assert(vg_present(&g)==-11);assert(vg_present(&g)==-11);transfer(vg_full());assert(!memcmp(guest,host,sizeof(guest)));
 struct vg_rect a={100,230,16,16},b={103,235,16,16},u={100,230,19,21};
 vg_damage(&g,a);vg_damage(&g,b);eq(g.dirty,u);for(unsigned y=u.y;y<u.y+u.h;y++)for(unsigned x=u.x;x<u.x+u.w;x++)guest[y*VG_WIDTH+x]^=0x0000ffff;
 assert(vg_present(&g)==-11);assert(g.transfer_bytes==VG_BYTES+1596&&g.transfer_frames==2);transfer(u);assert(!memcmp(guest,host,sizeof(guest)));assert(!vg_present(&g));
 struct vg_rect edge={VG_WIDTH-1,VG_HEIGHT-1,1,1};vg_damage(&g,edge);guest[VG_WIDTH*VG_HEIGHT-1]=0xabad1dea;assert(vg_present(&g)==-11);transfer(edge);assert(!memcmp(guest,host,sizeof(guest)));assert(g.transfer_bytes==VG_BYTES+1600&&g.transfer_frames==3);
 uint32_t src[64],dst[64],ref[64];for(unsigned i=0;i<64;i++)src[i]=0x456789abu+i;
 for(unsigned a=0;a<8;a++)for(unsigned b=0;b<8;b++)for(unsigned n=0;n<128;n++){memset(dst,0xa5,sizeof(dst));memset(ref,0xa5,sizeof(ref));memcpy((uint8_t*)ref+a,(uint8_t*)src+b,n);vg_copy_pixels((uint8_t*)dst+a,(uint8_t*)src+b,n);assert(!memcmp(dst,ref,sizeof(dst)));}
 printf("[GPU] PASS dirty union, 2D offset, full/partial/edge transfer, matching flush, fences, empty frame and 8192 byte-copy cases\n");
 printf("[GPU] 19x21 cursor update: %llu vs %u bytes (%.4f%%)\n",(unsigned long long)vg_rect_bytes(u),VG_BYTES,100.0*(double)vg_rect_bytes(u)/VG_BYTES);
 return 0;
}
