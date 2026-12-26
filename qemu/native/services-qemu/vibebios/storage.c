#include "drivers.h"
#include "../virtio.h"
#include "private-dma.h"
VB_DMA(struct vio_dma_storage)
_Static_assert(VB_SLOTS==VIO_SLOTS,"BIO depth");
static unsigned online(void){return __atomic_load_n(&vio_online,__ATOMIC_ACQUIRE);}
static int probe(uintptr_t b){return online()?-19:vio_probe(b);}
static int attach(struct blockdev *d,uintptr_t b,unsigned irq){
    if(online())return -16;
    if(!d||prepare())return -22;
    return vio_init(d,&pool,b,irq);
}
static void shutdown(void){vio_shutdown(&pool);}
static unsigned pending(void){return vio_inflight;}
static unsigned interrupts(void){return vio_interrupts;}
static void set_wait(vb_wait wait){vio_wait_result=wait;}
const struct vb_storage_ops vb_storage={
    {VB_BLOCK,1,0,sizeof vb_storage},probe,attach,shutdown,online,vio_irq_id,
    vio_service,vio_notify,pending,interrupts,set_wait
};
#if defined(VM_BIO_TEST) || defined(VM_IO_CANCEL_TEST)
void vb_defer(unsigned v){vio_test_defer_notify=v;}
unsigned vb_deferred(void){return vio_test_defer_notify;}
void vb_resume(void){vio_lock();vio_test_defer_notify=0;VREG(0x50)=0;vio_unlock();}
int vb_sync(enum bio_op op,uint64_t sector,unsigned char *out,const unsigned char *in){
    return vio_sync(op,sector,out,in);
}
#endif
