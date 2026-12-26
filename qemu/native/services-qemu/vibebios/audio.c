#include "drivers.h"
#include "../virtio-sound.h"
#include "private-dma.h"
VB_DMA(struct vs_dma)
static struct vs_device dev;
static int probe(uintptr_t b){return dev.dma?-19:vmmio_probe(b,25);}
static int attach(uintptr_t b){
    if(dev.dma)return -16;
    if(prepare())return -22;
    int r=vs_attach(&dev,&pool,b);
    if(r)dev.failed=1;
    return r;
}
static int shutdown(void){return vs_shutdown(&dev,&pool);}
static int status(void){return dev.ready?1:dev.failed?-5:-19;}
static void poll(void){vs_poll(&dev);}
static int submit(const int16_t *pcm,unsigned bytes){
    return pcm && bytes==VM_AUDIO_BYTES?vs_submit(&dev,pcm):-22;
}
const struct vb_audio_ops vb_audio={{VB_AUDIO,1,0,sizeof vb_audio},probe,attach,shutdown,status,poll,submit};
