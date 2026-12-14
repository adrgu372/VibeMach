/* Native GPU test. The GPU renders to private memory; CPU copies result into
 * an ordinary VibeOS window if requested. No desktop compositor changes. */
#include "vibe.h"
#define SIDE 128
static int verify(const uint32_t *p,uint32_t fg,uint32_t bg) {
    unsigned bad=0,painted=0;
    for (unsigned y=0;y<SIDE;y++) for(unsigned x=0;x<SIDE;x++) {
        uint32_t c=p[y*SIDE+x];
        if(c==fg) painted++; else if(c!=bg) bad++;
        if(x>=10&&y>=10&&x+y<=125&&c!=fg) bad++;
        if((x<6||y<6||x+y>=131)&&c!=bg) bad++;
    }
    return bad||!painted;
}
static void show(kapi_t *k,int wid,const uint32_t *src) {
    int w,h; uint32_t *p=k->window_get_buffer(wid,&w,&h);
    if(!p||w<=0||h<=0) return;
    /* Nearest-neighbor display only; no CPU triangle rasterization. */
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
        unsigned sx=(unsigned)x*SIDE/(unsigned)w, sy=(unsigned)y*SIDE/(unsigned)h;
        p[y*w+x]=src[sy*SIDE+sx]&0x00ffffffu;
    }
    k->window_invalidate(wid);
}
int main(kapi_t *k,int argc,char **argv) {
    if(k->version<4||!k->v3d_available||!k->v3d_triangle||!k->v3d_available()) {
        k->puts("V3D unavailable: enable /etc/v3d_probe and check boot selftest.\n"); return 1;
    }
    uint32_t *p=k->malloc(SIDE*SIDE*4); if(!p) return 1;
    uint32_t bg=0xff101010u, fg=0xff969696u;
    int rc=k->v3d_triangle(8,8,120,8,8,120,fg,bg,p,SIDE*SIDE);
    if(rc||verify(p,fg,bg)) { k->puts("V3D runtime test FAIL rc=");k->print_int(rc);k->puts("\n");k->free(p);return 1; }
    k->puts("V3D runtime triangle PASS (128x128, GPU fragment shader).\n");
    if(argc>1 && strcmp(argv[1],"--window")==0) {
        if(!k->window_create||!k->window_get_buffer||!k->window_poll_event||!k->window_invalidate||!k->window_destroy) {
            k->puts("Run --window locally from the desktop terminal.\n"); k->free(p); return 1;
        }
        int wid=k->window_create(100,100,384,412,"V3D hardware triangle");
        if(wid<0){k->free(p);return 1;}
        show(k,wid,p);
        for(;;) {
            int ev,a,b,c;
            if(k->window_poll_event(wid,&ev,&a,&b,&c)) {
                if(ev==WIN_EVENT_CLOSE) break;
                if(ev==WIN_EVENT_RESIZE) show(k,wid,p);
            }
            k->yield();
        }
        k->window_destroy(wid);
    }
    k->free(p); return 0;
}
