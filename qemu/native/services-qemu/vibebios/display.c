#include "io.h"
#include "../virtio-gpu.h"
static struct vg_device g;
static struct vk_dma_pool pool;
static uint8_t pages[4096] __attribute__((aligned(4096)));
_Static_assert(sizeof(struct vg_dma)<=sizeof pages,"GPU DMA");
static int probe(uintptr_t b){return g.dma ? -19 : vmmio_probe(b,16);}
static int attach(uintptr_t b,uint64_t fb,uint32_t w,uint32_t h){
    if(g.dma)return -16;
    if(vk_dma_init(&pool,pages,(uintptr_t)pages,sizeof pages))return -22;
    return vg_attach(&g,&pool,b,fb,w,h);
}
static int shutdown(void){return vg_shutdown(&g,&pool);}
static void service(void){vg_service(&g);}
static int status(struct vb_frame *s){
    if(!g.ready || g.failed)return -19;
    *s=(struct vb_frame){g.width,g.height,g.present_stage||g.pending,g.present_ack,
                        g.transfer_frames,g.transfer_bytes};
    return 0;
}
static void reset(void){
    g.present_ack=0;
    g.dirty=(struct vg_rect){0,0,g.width,g.height};
    g.transfer_bytes=g.transfer_frames=0;
}
static int present(void){return vg_present(&g);}
static void damage(uint32_t x,uint32_t y,uint32_t w,uint32_t h){
    vg_damage(&g,(struct vg_rect){x,y,w,h});
}
const struct vb_display_ops vb_display={
    {VB_GPU,1,0,sizeof vb_display},probe,attach,shutdown,service,status,reset,present,damage
};
