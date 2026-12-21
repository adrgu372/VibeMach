#include "vibe/ui.h"
#include "ui-font.h"
int vui_surface_valid(const struct vui_surface *s){if(!s||!s->pixels||!s->width||!s->height||s->width>INT32_MAX||s->height>INT32_MAX||s->stride<s->width)return 0;uint64_t span=(uint64_t)(s->height-1)*s->stride+s->width;return span<=SIZE_MAX/sizeof(uint32_t);}
static int clip(const struct vui_surface *s,struct vui_rect r,unsigned *x,unsigned *y,unsigned *w,unsigned *h){if(!vui_surface_valid(s)||r.w<=0||r.h<=0)return 0;int64_t left=r.x,top=r.y,right=left+r.w,bottom=top+r.h;if(left<0)left=0;if(top<0)top=0;if(right>s->width)right=s->width;if(bottom>s->height)bottom=s->height;if(right<=left||bottom<=top)return 0;*x=(unsigned)left;*y=(unsigned)top;*w=(unsigned)(right-left);*h=(unsigned)(bottom-top);return 1;}
int vui_fill(struct vui_surface *s,struct vui_rect r,uint32_t color){if(!vui_surface_valid(s))return -1;unsigned x,y,w,h;if(!clip(s,r,&x,&y,&w,&h))return 0;for(unsigned j=0;j<h;j++){uint32_t *p=s->pixels+(size_t)(y+j)*s->stride+x;for(unsigned i=0;i<w;i++)p[i]=color;}return 0;}
static unsigned mix(unsigned a,unsigned b,unsigned alpha){return (a*alpha+b*(255-alpha)+127)/255;}
static uint32_t over(uint32_t dst,uint32_t src,unsigned opacity){unsigned a=((src>>24)*opacity+127)/255;if(!a)return dst;if(a==255)return src|0xff000000u;return 0xff000000u|(mix((src>>16)&255,(dst>>16)&255,a)<<16)|(mix((src>>8)&255,(dst>>8)&255,a)<<8)|mix(src&255,dst&255,a);}
/* Source and destination buffers must not overlap. */
int vui_blend(struct vui_surface *dst,const struct vui_surface *src,int32_t dx,int32_t dy,unsigned opacity){if(!vui_surface_valid(dst)||!vui_surface_valid(src)||opacity>255)return -1;unsigned x,y,w,h;if(!clip(dst,(struct vui_rect){dx,dy,(int32_t)src->width,(int32_t)src->height},&x,&y,&w,&h))return 0;unsigned sx=(unsigned)((int64_t)x-dx),sy=(unsigned)((int64_t)y-dy);for(unsigned j=0;j<h;j++){uint32_t *d=dst->pixels+(size_t)(y+j)*dst->stride+x;const uint32_t *s=src->pixels+(size_t)(sy+j)*src->stride+sx;for(unsigned i=0;i<w;i++)d[i]=over(d[i],s[i],opacity);}return 0;}

static unsigned glyph_index(const unsigned char **position) {
    const unsigned char *text = *position;
    unsigned first = *text++, code = first;
    if (first >= 0xc2 && first <= 0xdf && (*text & 0xc0) == 0x80) {
        code = (first & 31u) << 6 | (*text++ & 63u);
    } else if (first >= 0x80) {
        unsigned remaining = first >= 0xf0 && first <= 0xf4 ? 3 :
                             first >= 0xe0 && first <= 0xef ? 2 : 0;
        while (remaining && (*text & 0xc0) == 0x80) {
            remaining--;
            text++;
        }
        code = '?';
    }
    *position = text;
    if (code >= 32 && code <= 126) return code - 32;
    for (unsigned index = 0; index < sizeof(ui_romanian) / sizeof(ui_romanian[0]); index++)
        if (code == ui_romanian[index]) return 95 + index;
    return '?' - 32;
}

int vui_text(struct vui_surface *dst, int32_t x, int32_t y, const char *label, uint32_t color) {
    if (!vui_surface_valid(dst) || !label) return -1;
    if ((int64_t)y + UI_FONT_HEIGHT <= 0 || y >= (int32_t)dst->height) return 0;
    const unsigned char *text = (const unsigned char *)label;
    int64_t left = x;
    while (*text && left < dst->width) {
        const struct ui_glyph *glyph = &ui_glyphs[glyph_index(&text)];
        for (unsigned row = 0; row < UI_FONT_HEIGHT; row++) {
            int64_t top = (int64_t)y + row;
            if (top < 0 || top >= dst->height) continue;
            for (unsigned column = 0; column < UI_FONT_WIDTH; column++) {
                int64_t at = left + column;
                if (at < 0 || at >= dst->width || !(glyph->row[row] & (1u << column))) continue;
                uint32_t *pixel = &dst->pixels[(size_t)top * dst->stride + (size_t)at];
                *pixel = over(*pixel, color, 255);
            }
        }
        left += glyph->advance;
    }
    return 0;
}
static int find(const struct vui_wm *m,uint32_t id){for(unsigned i=0;i<m->count;i++)if(m->windows[i].id==id)return (int)i;return -1;}
int vui_wm_add(struct vui_wm *m,uint32_t id,struct vui_rect r){if(!m||m->count>=VUI_WINDOWS||!id||find(m,id)>=0||r.w<=0||r.h<=0)return -1;m->windows[m->count++]=(struct vui_window){id,r};m->focus=id;return 0;}
int vui_wm_remove(struct vui_wm *m,uint32_t id){int i=find(m,id);if(i<0)return -1;for(unsigned j=(unsigned)i+1;j<m->count;j++)m->windows[j-1]=m->windows[j];m->count--;if(m->focus==id)m->focus=m->count?m->windows[m->count-1].id:0;return 0;}
int vui_wm_move(struct vui_wm *m,uint32_t id,int32_t x,int32_t y){int i=find(m,id);if(i<0)return -1;m->windows[i].rect.x=x;m->windows[i].rect.y=y;return 0;}
uint32_t vui_wm_hit(const struct vui_wm *m,int32_t x,int32_t y){for(unsigned j=m->count;j;j--){const struct vui_window *w=&m->windows[j-1];int64_t rx=(int64_t)x-w->rect.x,ry=(int64_t)y-w->rect.y;if(rx>=0&&ry>=0&&rx<w->rect.w&&ry<w->rect.h)return w->id;}return 0;}
int vui_wm_focus(struct vui_wm *m,uint32_t id){int i=find(m,id);if(i<0)return -1;struct vui_window w=m->windows[i];for(unsigned j=(unsigned)i+1;j<m->count;j++)m->windows[j-1]=m->windows[j];m->windows[m->count-1]=w;m->focus=id;return 0;}
