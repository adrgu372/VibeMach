#include "vibe/libc.h"
#include "vibe/ui.h"
#define SURFACE_ADDR (VM_ANON_BASE+32u*VM_ANON_PAGE_BYTES)
#define TILE 24u
static void check(int ok,unsigned step){if(!ok){vibe_printf("[DESKTOP] FAIL step %u errno %d\n",step,vibe_errno);vibe_exit(1);}}
static void paint(struct vm_display_info *d,struct vui_surface *tile,struct vui_surface windows[2],struct vui_wm *wm,int mx,int my){
 for(unsigned y=0;y<d->height;y+=TILE){unsigned n=d->height-y;if(n>TILE)n=TILE;tile->height=n;
  for(unsigned j=0;j<n;j++){unsigned k=y+j;uint32_t color=0xff000000u|((15+k/6)<<16)|((31+k/6)<<8)|(63+k/4);vui_fill(tile,(struct vui_rect){0,(int)j,(int)d->width,1},color);}
  vui_fill(tile,(struct vui_rect){0,-(int)y,(int)d->width,25},0xff182638);vui_fill(tile,(struct vui_rect){12,6-(int)y,65,13},0xff4c80ba);
  for(unsigned i=0;i<wm->count;i++){struct vui_window *w=&wm->windows[i];struct vui_surface *s=&windows[w->id-1];int x=w->rect.x,wy=w->rect.y-(int)y;vui_fill(tile,(struct vui_rect){x+4,wy+5,w->rect.w,w->rect.h},0xff172335);vui_blend(tile,s,x,wy,255);}
  vui_fill(tile,(struct vui_rect){(int)d->width/2-85,(int)d->height-44-(int)y,170,34},0xff263e59);for(int i=0;i<5;i++)vui_fill(tile,(struct vui_rect){(int)d->width/2-73+i*30,(int)d->height-38-(int)y,22,22},0xff79a3d8-(uint32_t)(i*0x00090903));
  vui_fill(tile,(struct vui_rect){mx,my-(int)y,3,13},0xffffffff);vui_fill(tile,(struct vui_rect){mx,my-(int)y,10,3},0xffffffff);
  struct vm_display_blit b={0,y,d->width,n,tile->stride*4,0,(uintptr_t)tile->pixels};check(!vibe_display_blit(&b),11);
 }
 int r=-1;for(unsigned tries=0;tries<300;tries++){r=vibe_display_present();if(!r)break;check(vibe_errno==11,12);vibe_nanosleep(10000000);}check(!r,13);
}
int main(int argc,char **argv,char **envp){(void)envp;int once=argc>1&&!strcmp(argv[1],"--once");struct vm_display_info d;check(!vibe_display_open(&d)&&d.width==640&&d.height==480&&d.format==VM_PIX_XRGB8888,1);struct vm_input_info input;check(!vibe_input_info(&input),2);if(once)check(input.devices==2,3);
 uint32_t *shared=vibe_map_any(8*4096);check(shared!=0,4);for(unsigned i=0;i<128*64;i++)shared[i]=0;char *args[]={(char*)"/bin/surface-client",(char*)"paint",0};long child=vibe_spawn_suspended(args[0],args,0);check(child>0,5);struct vm_share sh={(uintptr_t)shared,SURFACE_ADDR,8*4096,VM_PROT_READ|VM_PROT_WRITE,0};check(!vibe_share_child(child,&sh)&&!vibe_child_control(child,VM_CHILD_RESUME)&&vibe_wait(child)==0&&shared[0]==0xff284f7a,6);
 uint32_t *window=vibe_malloc(160*100*4),*pixels=vibe_malloc(d.width*TILE*4);check(window&&pixels,7);struct vui_surface windows[2]={{shared,128,64,128},{window,160,100,160}},tile={pixels,d.width,TILE,d.width};vui_fill(&windows[1],(struct vui_rect){0,0,160,100},0xfff5f6f7);vui_fill(&windows[1],(struct vui_rect){0,0,160,16},0xff3d6c93);for(int i=0;i<4;i++){vui_fill(&windows[1],(struct vui_rect){8,24+i*16,12,10},0xffdba957);vui_fill(&windows[1],(struct vui_rect){28,26+i*16,105-i*10,5},0xff92a7b9);}
 struct vui_wm wm={0};check(!vui_wm_add(&wm,1,(struct vui_rect){120,85,128,64})&&!vui_wm_add(&wm,2,(struct vui_rect){205,120,160,100}),8);int mx=320,my=240,drag=0,offx=0,offy=0;paint(&d,&tile,windows,&wm,mx,my);vibe_printf("[DESKTOP] PASS shared client surface, userspace compositor and VirtIO GPU present; input devices=%u\n",input.devices);
 if(!once){vibe_printf("Desktop demo: move mouse, drag windows, ESC exits\n");for(;;){struct vm_input_event e;int dirty=0,quit=0;while(!vibe_input_read(&e)){if(e.type==VM_EV_KEY&&e.code==1&&e.value==1){quit=1;break;}if(e.type==VM_EV_REL){if(e.code==0){int64_t n=(int64_t)mx+e.value;mx=n<0?0:n>=d.width?(int)d.width-1:(int)n;}else if(e.code==1){int64_t n=(int64_t)my+e.value;my=n<0?0:n>=d.height?(int)d.height-1:(int)n;}if(mx<0)mx=0;if(mx>=(int)d.width)mx=(int)d.width-1;if(my<0)my=0;if(my>=(int)d.height)my=(int)d.height-1;dirty=1;}if(e.type==VM_EV_KEY&&e.code==272){if(e.value){uint32_t id=vui_wm_hit(&wm,mx,my);if(id){vui_wm_focus(&wm,id);struct vui_rect r=wm.windows[wm.count-1].rect;drag=(int)id;offx=mx-r.x;offy=my-r.y;dirty=1;}}else drag=0;}if(drag&&dirty)vui_wm_move(&wm,(uint32_t)drag,mx-offx,my-offy);}if(quit)break;if(dirty)paint(&d,&tile,windows,&wm,mx,my);vibe_nanosleep(20000000);}}
 vibe_free(window);vibe_free(pixels);check(!vibe_unmap(shared,8*4096)&&!vibe_display_close(),9);return 0;
}
