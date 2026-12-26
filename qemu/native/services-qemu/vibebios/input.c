#include "io.h"
#include "../virtio-input.h"
static struct vi_device dev[2];
static struct vi_events events;
static struct vk_dma_pool pool;
static uint8_t pages[8192] __attribute__((aligned(4096)));
_Static_assert(sizeof(struct vi_dma)<=4096,"input DMA");
static int probe(uintptr_t b){return dev[0].dma && dev[1].dma ? -19 : vmmio_probe(b,18);}
static int attach(uintptr_t b){
    if(!pool.pages && vk_dma_init(&pool,pages,(uintptr_t)pages,sizeof pages))return -22;
    for(unsigned i=0;i<2;i++)if(!dev[i].dma)return vi_attach(&dev[i],&pool,b);
    return -28;
}
static int shutdown(uintptr_t b){
    for(unsigned i=0;i<2;i++)if(dev[i].dma && dev[i].base==b)return vi_shutdown(&dev[i],&pool);
    return 0;
}
static void poll(void){for(unsigned i=0;i<2;i++)vi_poll(&dev[i],&events);}
static void clear(void){events.head=events.count=0;}
static void info(struct vm_input_info *s){
    *s=(struct vm_input_info){0,events.dropped};
    for(unsigned i=0;i<2;i++)if(dev[i].dma && !dev[i].failed)s->devices++;
}
static int get(struct vm_input_event *e){return vi_get(&events,e);}
const struct vb_input_ops vb_input={
    {VB_INPUT,1,0,sizeof vb_input},probe,attach,shutdown,poll,clear,info,get
};
