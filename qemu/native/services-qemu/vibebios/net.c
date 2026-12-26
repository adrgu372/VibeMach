#include "drivers.h"
#include "../virtio-net.h"
#include "private-dma.h"
VB_DMA(struct vnet_dma)
static struct vnet dev;
static int probe(uintptr_t b){return dev.queue?-19:vmmio_probe(b,1);}
static int attach(uintptr_t b,uint8_t *mac){
    if(dev.queue)return -16;
    if(!mac||prepare())return -22;
    return vnet_attach(&dev,&pool,b,mac);
}
static int shutdown(void){return vnet_shutdown(&dev,&pool);}
static int online(void){return dev.queue&&!dev.failed;}
static int send(void *ctx,const uint8_t *data,unsigned len){
    (void)ctx;
    return data?vnet_send(&dev,data,len):-22;
}
static int poll(vb_rx rx){
    if(!rx)return -22;
    vnet_poll(&dev,rx);
    return dev.failed?-5:0;
}
const struct vb_net_ops vb_net={{VB_NET,1,0,sizeof vb_net},probe,attach,shutdown,online,send,poll};
