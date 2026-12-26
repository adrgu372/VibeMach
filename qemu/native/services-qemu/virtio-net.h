#ifndef VIBE_VIRTIO_NET_H
#define VIBE_VIRTIO_NET_H
#include "dma.h"
#include "virtio-mmio.h"
#include "net.h"
#define VNET_Q 16u
#define VNET_HEADER 12u /* Modern virtio-net header, no offloads or merged RX. */
#define VNET_BUF (VNET_HEADER+VN_FRAME)
struct vnet_avail {uint16_t flags,idx,ring[VNET_Q],event;};
struct vnet_used {uint16_t flags,idx;struct vused_elem ring[VNET_Q];uint16_t event;};
struct vnet_ring {struct vdesc desc[VNET_Q] __attribute__((aligned(16)));volatile struct vnet_avail avail;volatile struct vnet_used used;uint8_t data[VNET_Q][VNET_BUF];};
struct vnet_dma {struct vnet_ring rx,tx;};
struct vnet {struct vk_dma_region region;struct vnet_dma *queue;uintptr_t base;uint16_t rx_done,tx_done;uint8_t tx_busy[VNET_Q];unsigned failed;};
static inline void vnet_fail(struct vnet *n){n->failed=1;vmmio_failed(n->base);}
static inline int vnet_config(struct vnet *n,struct vnet_ring *r,unsigned index){uint64_t desc,avail,used;if(vk_dma_translate(&n->region,r->desc,sizeof(r->desc),&desc)||vk_dma_translate(&n->region,&r->avail,sizeof(r->avail),&avail)||vk_dma_translate(&n->region,&r->used,sizeof(r->used),&used))return -22;r->avail.flags=1;return vmmio_config_queue(n->base,index,VNET_Q,desc,avail,used);}
static inline int vnet_attach(struct vnet *n,struct vk_dma_pool *pool,uintptr_t base,uint8_t mac[6]){
 uint32_t features;int r=vmmio_features(base,1u<<5,&features);if(r||!(features&(1u<<5))){vmmio_failed(base);return r?r:-95;}unsigned tries;for(tries=0;tries<8;tries++){unsigned gen=VMMIO(base,0xfc);vmmio_barrier();for(unsigned i=0;i<6;i++)mac[i]=*(volatile uint8_t*)(base+0x100+i);vmmio_barrier();if(gen==VMMIO(base,0xfc))break;}if(tries==8||!vn_mac_valid(mac)){vmmio_failed(base);return -5;}
 r=vk_dma_alloc(pool,sizeof(struct vnet_dma),&n->region);if(r){vmmio_failed(base);return r;}n->base=base;n->queue=(struct vnet_dma*)n->region.cpu;struct vnet_ring *rx=&n->queue->rx;
 if((r=vnet_config(n,rx,0))||(r=vnet_config(n,&n->queue->tx,1)))goto bad;
 for(unsigned i=0;i<VNET_Q;i++){uint64_t bus;if(vk_dma_translate(&n->region,rx->data[i],VNET_BUF,&bus)){r=-22;goto bad;}rx->desc[i]=(struct vdesc){bus,VNET_BUF,VDESC_WRITE,0};rx->avail.ring[i]=(uint16_t)i;}
 vmmio_barrier();rx->avail.idx=VNET_Q;vmmio_barrier();vmmio_driver_ok(base);VMMIO(base,0x50)=0;return 0;
 bad:vmmio_failed(base);if(!vmmio_reset(base)){vk_dma_free(pool,&n->region);n->queue=0;}else n->failed=1;return r;
}
static inline int vnet_reap_tx(struct vnet *n){struct vnet_ring *q=&n->queue->tx;uint16_t idx=q->used.idx;vmmio_barrier();if((uint16_t)(idx-n->tx_done)>VNET_Q){vnet_fail(n);return -5;}while(n->tx_done!=idx){struct vused_elem u=q->used.ring[n->tx_done%VNET_Q];if(u.id>=VNET_Q||!n->tx_busy[u.id]||u.len){vnet_fail(n);return -5;}n->tx_busy[u.id]=0;n->tx_done++;}return 0;}
static inline int vnet_send(void *context,const uint8_t *frame,unsigned length){struct vnet *n=context;if(!n->queue||n->failed)return -19;if(length<14||length>VN_FRAME)return -22;if(vnet_reap_tx(n))return -5;unsigned i;for(i=0;i<VNET_Q;i++)if(!n->tx_busy[i])break;if(i==VNET_Q)return -11;
 struct vnet_ring *q=&n->queue->tx;uint8_t *data=q->data[i];for(unsigned j=0;j<VNET_HEADER;j++)data[j]=0;vn_copy(data+VNET_HEADER,frame,length);uint64_t bus;if(vk_dma_translate(&n->region,data,VNET_HEADER+length,&bus))return -5;
 q->desc[i]=(struct vdesc){bus,VNET_HEADER+length,0,0};n->tx_busy[i]=1;uint16_t at=q->avail.idx;q->avail.ring[at%VNET_Q]=(uint16_t)i;vmmio_barrier();q->avail.idx=at+1;vmmio_barrier();VMMIO(n->base,0x50)=1;return 0;}
static inline void vnet_poll(struct vnet *n,void (*rx)(const uint8_t *,unsigned)){if(!n->queue||n->failed)return;if(vnet_reap_tx(n))return;struct vnet_ring *q=&n->queue->rx;uint16_t idx=q->used.idx;vmmio_barrier();if((uint16_t)(idx-n->rx_done)>VNET_Q){vnet_fail(n);return;}unsigned seen=0;while(n->rx_done!=idx){struct vused_elem u=q->used.ring[n->rx_done%VNET_Q];if(u.id>=VNET_Q||(seen&(1u<<u.id))||u.len<VNET_HEADER||u.len>VNET_BUF){vnet_fail(n);return;}seen|=1u<<u.id;const uint8_t *data=q->data[u.id];/* No checksum/gso features negotiated. */if(!data[0]&&!data[1])rx(data+VNET_HEADER,u.len-VNET_HEADER);else rx(NULL,0);
 uint16_t at=q->avail.idx;q->avail.ring[at%VNET_Q]=(uint16_t)u.id;vmmio_barrier();q->avail.idx=at+1;n->rx_done++;}
 if(seen){vmmio_barrier();VMMIO(n->base,0x50)=0;}vmmio_irq_ack(n->base);}
static inline int vnet_shutdown(struct vnet *n,struct vk_dma_pool *pool){if(!n->queue)return 0;if(vmmio_reset(n->base))return -5;n->queue=0;return vk_dma_free(pool,&n->region);}
#endif
