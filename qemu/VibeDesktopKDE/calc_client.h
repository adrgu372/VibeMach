/* SPDX-License-Identifier: GPL-3.0-only */
#include "vibe/calc_window.h"
static struct vibe_calc_surface *calc_surface;
static long calc_child=-1;
static unsigned calc_seq,calc_front,calc_closing;
static void calc_start(void){if(calc_child>=0)return;calc_surface=vibe_map_any(sizeof(*calc_surface));if(!calc_surface){notify("Cannot allocate calculator surface");return;}memset(calc_surface,0,sizeof(*calc_surface));calc_surface->version=VIBE_CALC_VERSION;calc_seq=calc_front=calc_closing=0;char *args[]={"/bin/vibecalc","desktop",0};long h=vibe_spawn_suspended(args[0],args,0);if(h>=0){struct vm_share s={(uintptr_t)calc_surface,VIBE_CALC_VA,sizeof(*calc_surface),VM_PROT_READ|VM_PROT_WRITE,0};if(!vibe_share_child(h,&s)&&!vibe_child_control(h,VM_CHILD_RESUME)){calc_child=h;return;}desktop_native(VM_SYS_KILL_CHILD,(uint64_t)h,0,0);vibe_wait(h);}vibe_unmap(calc_surface,sizeof(*calc_surface));calc_surface=0;notify("Cannot launch isolated calculator");}
static void calc_close(void){if(calc_surface){calc_closing=1;__atomic_store_n(&calc_surface->closing,1,__ATOMIC_RELEASE);}}
static void calc_poll(void){if(calc_child<0||!calc_surface)return;long r=desktop_native(VM_SYS_WAIT_NOHANG,(uint64_t)calc_child,0,0);if(r!=-11){vibe_unmap(calc_surface,sizeof(*calc_surface));calc_surface=0;calc_child=-1;calc_seq=0;if(!calc_closing)notify("Calculator process exited");calc_closing=0;window_damage(CALC);return;}if(!calc_closing&&__atomic_load_n(&calc_surface->state,__ATOMIC_ACQUIRE)==VC_READY&&calc_surface->seq!=calc_seq){if(calc_surface->front>1){calc_close();return;}calc_front=calc_surface->front;calc_seq=calc_surface->seq;window_damage(CALC);}}
static void calc_send(unsigned c){if(!calc_surface||calc_closing||__atomic_load_n(&calc_surface->state,__ATOMIC_ACQUIRE)!=VC_READY||calc_seq!=calc_surface->seq)return;calc_surface->command=c;__atomic_store_n(&calc_surface->state,VC_REQUEST,__ATOMIC_RELEASE);}
typedef struct {int x,y,cw,ch,pad,gap,disp_x,disp_y,disp_w,disp_h,gx,gy,cell_w,cell_h;} calc_layout_t;
static calc_layout_t calc_layout(const window_t *w){
    calc_layout_t l;
    l.x=w->x+1;l.y=w->y+TITLE_BAR_HEIGHT+1;l.cw=w->w-2;l.ch=w->h-TITLE_BAR_HEIGHT-3;
    l.pad=l.cw>=360?10:6;l.gap=l.cw>=360?4:2;
    l.disp_w=l.cw-2*l.pad;if(l.disp_w>640)l.disp_w=640;if(l.disp_w<40)l.disp_w=l.cw>48?l.cw-8:40;
    l.disp_h=l.ch/5;if(l.disp_h<30)l.disp_h=30;if(l.disp_h>84)l.disp_h=84;
    int area_h=l.ch-2*l.pad-l.disp_h-l.pad;
    l.cell_w=(l.cw-2*l.pad-3*l.gap)/4;if(l.cell_w>120)l.cell_w=120;if(l.cell_w<24)l.cell_w=24;
    l.cell_h=(area_h-3*l.gap)/4;if(l.cell_h>68)l.cell_h=68;if(l.cell_h<18)l.cell_h=18;
    int grid_w=4*l.cell_w+3*l.gap,grid_h=4*l.cell_h+3*l.gap;
    int total_h=l.disp_h+l.pad+grid_h;
    int top=l.y+max_i(l.pad,(l.ch-total_h)/2);
    l.disp_x=l.x+(l.cw-l.disp_w)/2;l.disp_y=top;
    l.gx=l.x+(l.cw-grid_w)/2;l.gy=top+l.disp_h+l.pad;
    return l;
}
static void draw_calc(window_t *w){
    calc_layout_t l=calc_layout(w);
    if(!calc_surface||!calc_seq){text(l.x+12,l.y+10,calc_child>=0?"Starting isolated calculator...":"Close and reopen to retry",INK,0);return;}
    rect(l.x,l.y,l.cw,l.ch,C(0x20262d));
    roundrect(l.disp_x,l.disp_y,l.disp_w,l.disp_h,6,C(0x13191e),255);
    char value[32];if(calc_surface->error)cpstr(value,sizeof(value),"Error - C to clear");else vibe_snprintf(value,sizeof(value),"%lld",(long long)calc_surface->value);
    int ty=l.disp_y+(l.disp_h-UI_GH)/2;if(ty<l.disp_y+2)ty=l.disp_y+2;
    damage_t old=clip;clip=intersect(clip,(damage_t){l.disp_x+2,l.disp_y+2,l.disp_x+l.disp_w-2,l.disp_y+l.disp_h-2});
    text(l.disp_x+10,ty,value,C(0xe6f4fa),0);
    if(calc_surface->op){char op[2]={(char)calc_surface->op,0};int ow=textwidth(op,0);text(l.disp_x+l.disp_w-12-ow,ty,op,C(0x68c6ff),0);}
    clip=old;
    static const char keys[]=VIBE_CALC_KEYS;
    for(unsigned i=0;i<16;i++){
        int col=(int)(i%4),row=(int)(i/4);
        int kx=l.gx+col*(l.cell_w+l.gap),ky=l.gy+row*(l.cell_h+l.gap);
        roundrect(kx,ky,l.cell_w,l.cell_h,5,col==3?C(0x285878):C(0x39444f),255);
        char key[2]={keys[i],0};int kytext=ky+(l.cell_h-UI_GH)/2;if(kytext<ky+1)kytext=ky+1;
        center(kx,kytext,l.cell_w,key,C(0xf0f5f8));
    }
}
static void calc_click(window_t *w){
    if(!calc_surface||!calc_seq)return;
    calc_layout_t l=calc_layout(w);
    if(mx<l.gx||my<l.gy)return;
    int col=(mx-l.gx)/(l.cell_w+l.gap),row=(my-l.gy)/(l.cell_h+l.gap);
    if(col<0||col>3||row<0||row>3)return;
    int kx=l.gx+col*(l.cell_w+l.gap),ky=l.gy+row*(l.cell_h+l.gap);
    if(mx>=kx+l.cell_w||my>=ky+l.cell_h)return;
    static const char keys[]=VIBE_CALC_KEYS;calc_send((unsigned)keys[row*4+col]);
}
