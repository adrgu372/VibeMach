#ifndef VIBE_GPU_WIRE_H
#define VIBE_GPU_WIRE_H
#include <stdint.h>
#include "abi/display_calls.h"
#define VG_WIDTH 640u
#define VG_HEIGHT 480u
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
static inline int vg_blit_valid(const struct vm_display_blit *r){if(!r->width||!r->height||r->x>=VG_WIDTH||r->y>=VG_HEIGHT||r->width>VG_WIDTH-r->x||r->height>VG_HEIGHT-r->y||r->stride<r->width*4||r->stride>VG_WIDTH*4||r->reserved||!r->pixels)return 0;uint64_t span=(uint64_t)(r->height-1)*r->stride+(uint64_t)r->width*4;return span<=UINT64_MAX-r->pixels;}
#endif
