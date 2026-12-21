#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "vibe/ui.h"
#include "gpu-wire.h"
#include "input.h"
int main(void){
 uint32_t base_text[16*16]={0},romanian_text[16*16]={0};
 struct vui_surface base={base_text,16,16,16},romanian={romanian_text,16,16,16};
 assert(!vui_text(&base,0,0,"t",0xffeeeeee)&&!vui_text(&romanian,0,0,"ț",0xffeeeeee));
 assert(memcmp(base_text,romanian_text,sizeof(base_text))!=0);
 assert(!vui_text(&romanian,-5,-5,"Aplicații",0xffeeeeee));
 uint32_t pixels[48],src[9];for(unsigned i=0;i<48;i++)pixels[i]=0x12345678;struct vui_surface d={pixels+1,6,6,7},s={src,3,3,3};assert(!vui_fill(&d,(struct vui_rect){-3,-2,99,99},0xff000000));for(unsigned y=0;y<6;y++){for(unsigned x=0;x<6;x++)assert(pixels[1+y*7+x]==0xff000000);assert(pixels[1+y*7+6]==0x12345678);}assert(pixels[0]==0x12345678);
 for(unsigned i=0;i<9;i++)src[i]=0x80ff0000;assert(!vui_blend(&d,&s,-1,-1,255)&&pixels[1]==0xff800000&&pixels[1+2*7]==0xff000000);assert(!vui_blend(&d,&s,INT32_MAX,INT32_MIN,255));assert(vui_blend(&d,&s,0,0,256)==-1);
 struct vui_wm wm={0};assert(!vui_wm_add(&wm,1,(struct vui_rect){0,0,20,20})&&!vui_wm_add(&wm,2,(struct vui_rect){10,10,20,20}));assert(vui_wm_hit(&wm,15,15)==2&&!vui_wm_focus(&wm,1)&&vui_wm_hit(&wm,15,15)==1);assert(!vui_wm_move(&wm,1,-20,-20)&&vui_wm_hit(&wm,15,15)==2&&!vui_wm_remove(&wm,2)&&wm.focus==1&&vui_wm_hit(&wm,15,15)==0);assert(vui_wm_remove(&wm,2)==-1);
 struct vm_display_blit r={.x=1,.y=2,.width=VG_WIDTH-1,.height=VG_HEIGHT-2,.stride=VG_WIDTH*4,.pixels=0x80040000};assert(vg_blit_valid(&r));r.width=VG_WIDTH;assert(!vg_blit_valid(&r));r.width=VG_WIDTH-1;r.pixels=UINT64_MAX-8;assert(!vg_blit_valid(&r));r.pixels=1;r.stride=4;assert(!vg_blit_valid(&r));
 struct vi_events q={0};struct vm_input_event e;for(unsigned k=0;k<20000;k++){assert(!vi_put(&q,(struct vm_input_event){VM_EV_KEY,30,(int32_t)k})&&!vi_get(&q,&e)&&e.value==(int32_t)k);}for(unsigned k=0;k<VI_RING;k++)assert(!vi_put(&q,(struct vm_input_event){VM_EV_REL,0,(int32_t)k}));assert(vi_put(&q,(struct vm_input_event){VM_EV_KEY,30,1})==-28&&q.dropped==1);for(unsigned k=0;k<VI_RING;k++)assert(!vi_get(&q,&e)&&e.value==(int32_t)k);assert(vi_get(&q,&e)==-11);
 puts("[UI] PASS clipping/alpha, Romanian glyphs, WM focus and hit-test, GPU bounds, 20000 input events and overflow");return 0;
}
