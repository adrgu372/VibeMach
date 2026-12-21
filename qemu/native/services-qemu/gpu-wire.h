#ifndef VIBE_GPU_WIRE_H
#define VIBE_GPU_WIRE_H
#include <stdint.h>
#include "abi/display_calls.h"
#define VG_WIDTH 1920u
#define VG_HEIGHT 1080u
#define VG_BYTES (VG_WIDTH*VG_HEIGHT*4u)
#define VG_RESOURCE 1u
#define VG_FLAG_FENCE 1u
#define VG_OK 0x1100u
#define VG_CREATE 0x101u
#define VG_SCANOUT 0x103u
#define VG_FLUSH 0x104u
#define VG_TRANSFER 0x105u
#define VG_BACKING 0x106u
struct vg_header {uint32_t type,flags;uint64_t fence;uint32_t ctx;uint8_t ring,pad[3];};
struct vg_rect {uint32_t x,y,w,h;};
struct vg_create {struct vg_header h;uint32_t resource,format,width,height;};
struct vg_backing {struct vg_header h;uint32_t resource,count;uint64_t addr;uint32_t length,pad;};
struct vg_scanout {struct vg_header h;struct vg_rect rect;uint32_t scanout,resource;};
struct vg_transfer {struct vg_header h;struct vg_rect rect;uint64_t offset;uint32_t resource,pad;};
struct vg_flush {struct vg_header h;struct vg_rect rect;uint32_t resource,pad;};
_Static_assert(sizeof(struct vg_header)==24&&sizeof(struct vg_create)==40&&sizeof(struct vg_backing)==48&&sizeof(struct vg_scanout)==48&&sizeof(struct vg_transfer)==56&&sizeof(struct vg_flush)==48,"VirtIO GPU wire sizes");
static inline struct vg_header vg_hdr(unsigned op){return (struct vg_header){.type=op};}
static inline struct vg_rect vg_full(void){return (struct vg_rect){0,0,VG_WIDTH,VG_HEIGHT};}
/* Accumulate a bounded dirty rectangle. All inputs are validated blits. */
static inline int vg_rect_valid(struct vg_rect r){return r.w&&r.h&&r.x<VG_WIDTH&&r.y<VG_HEIGHT&&r.w<=VG_WIDTH-r.x&&r.h<=VG_HEIGHT-r.y;}
static inline struct vg_rect vg_union(struct vg_rect a,struct vg_rect b){
 if(!vg_rect_valid(b))return a;
 if(!vg_rect_valid(a))return b;
 uint32_t x=a.x<b.x?a.x:b.x,y=a.y<b.y?a.y:b.y;
 uint32_t x1=a.x+a.w>b.x+b.w?a.x+a.w:b.x+b.w,y1=a.y+a.h>b.y+b.h?a.y+a.h:b.y+b.h;
 return (struct vg_rect){x,y,x1-x,y1-y};
}
static inline uint64_t vg_offset(struct vg_rect r){return ((uint64_t)r.y*VG_WIDTH+r.x)*4u;}
static inline uint64_t vg_rect_bytes(struct vg_rect r){return (uint64_t)r.w*r.h*4u;}
static inline struct vg_transfer vg_transfer_rect(struct vg_rect r){return (struct vg_transfer){.h=vg_hdr(VG_TRANSFER),.rect=r,.offset=vg_offset(r),.resource=VG_RESOURCE};}
static inline struct vg_flush vg_flush_rect(struct vg_rect r){return (struct vg_flush){.h=vg_hdr(VG_FLUSH),.rect=r,.resource=VG_RESOURCE};}
/* Kernel display-only fast path; preserve byte-exact unaligned copies. */
typedef uint32_t vg_word __attribute__((may_alias));
static inline void vg_copy_pixels(void *dst,const void *src,unsigned n){
 if(!(((uintptr_t)dst|(uintptr_t)src|n)&3u)){
  vg_word *p=dst;const vg_word *q=src;unsigned words=n/4;
  while(words>=4){p[0]=q[0];p[1]=q[1];p[2]=q[2];p[3]=q[3];p+=4;q+=4;words-=4;}
  while(words--)*p++=*q++;
 }else{uint8_t *p=dst;const uint8_t *q=src;while(n--)*p++=*q++;}
}
static inline int display_blit_fits(const struct vm_display_blit *r, unsigned width, unsigned height) {
    if (!r->width || !r->height || r->x >= width || r->y >= height ||
        r->width > width - r->x || r->height > height - r->y ||
        r->stride < r->width * 4 || r->stride > width * 4 || r->reserved || !r->pixels)
        return 0;
    uint64_t span = (uint64_t)(r->height - 1) * r->stride + (uint64_t)r->width * 4;
    return span <= UINT64_MAX - r->pixels;
}
static inline int vg_blit_valid(const struct vm_display_blit *r) {
    return display_blit_fits(r, VG_WIDTH, VG_HEIGHT);
}
#endif
