#ifndef VIBE_UI_H
#define VIBE_UI_H
#include <stdint.h>
#include <stddef.h>
/* Lightweight userspace surface library. Pixels are 0xAARRGGBB; the
 * destination is treated as opaque for straight-alpha source-over. */
struct vui_surface {uint32_t *pixels;unsigned width,height,stride;};
struct vui_rect {int32_t x,y,w,h;};
int vui_fill(struct vui_surface *,struct vui_rect,uint32_t);
int vui_blend(struct vui_surface *,const struct vui_surface *,int32_t,int32_t,unsigned);
int vui_text(struct vui_surface *,int32_t,int32_t,const char *,uint32_t);
int vui_surface_valid(const struct vui_surface *);
#define VUI_WINDOWS 16u
struct vui_window {uint32_t id;struct vui_rect rect;};
struct vui_wm {struct vui_window windows[VUI_WINDOWS];unsigned count;uint32_t focus;};
int vui_wm_add(struct vui_wm *,uint32_t,struct vui_rect);
int vui_wm_remove(struct vui_wm *,uint32_t);
int vui_wm_move(struct vui_wm *,uint32_t,int32_t,int32_t);
uint32_t vui_wm_hit(const struct vui_wm *,int32_t,int32_t);
int vui_wm_focus(struct vui_wm *,uint32_t);
#endif
