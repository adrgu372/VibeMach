/*
 * BCM2837 native HDMI PCM output; independent MAI/DMA implementation.
 * Register programming reference: Circle hdmisoundbasedevice.cpp,
 * R. Stange (2021-2024), https://github.com/rsta2/circle/
 * No firmware audio service or VCHIQ required. Fixed 48 kHz stereo S16LE.
 */
#include "pi-audio.h"
#include "pi-audio-core.h"
#include "vm-pi-driver.h"
#include "abi/audio_calls.h"
#define HDMI 0x3f902000u
#define HD 0x3f808000u
#define CM 0x3f101000u
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define DMA 0x3f007000u
#define DMA_ENABLE 0x3f007ff0u
#define AUDIO_PACKET (1u<<4)
#define HDMI_PACKETS (1u<<16)
#define DMA_ACTIVE 1u
#define DMA_ERROR (1u<<8)
#define MAI_ENABLE ((2u<<4)|(1u<<12)|(1u<<13)|(1u<<3))
#define MAI_RESET ((1u<<0)|(1u<<1)|(1u<<2)|(1u<<9)|(1u<<15))
#define NBUF 12u
#define NSAMPLES (VM_AUDIO_FRAMES*2)
struct audio_cb {uint32_t ti,src,dst,len,stride,next,reserved[2];};
static struct audio_cb cb[NBUF] __attribute__((aligned(64)));
static uint32_t samples[NBUF][NSAMPLES] __attribute__((aligned(64)));
static unsigned head,count,active,frame,channel;
static int ready,failed,cancel,playing;
static uintptr_t dma_reg;
static uint32_t bus(const void *p){return (uint32_t)(uintptr_t)p|0xc0000000u;}
static void clean(const void *p,unsigned n){
    uint64_t ctr;asm volatile("mrs %0,ctr_el0":"=r"(ctr));
    uintptr_t l=4u<<((ctr>>16)&15),end=(uintptr_t)p+n;
    for(uintptr_t a=(uintptr_t)p&~(l-1);a<end;a+=l)asm volatile("dc cvac,%0"::"r"(a):"memory");
    asm volatile("dsb sy":::"memory");
}
static int wait_bit(uintptr_t reg,uint32_t bit,int on,unsigned us){
    uint32_t start=hal_get_time_us();do{if(!!(REG(reg)&bit)==on)return 0;}while(hal_get_time_us()-start<us);return -110;
}
static void mute(void){
    REG(HD+0x14)=(1u<<15)|6u;
    REG(HDMI+0x2c4)|=1u<<25;
    playing=0;
}
static int reset_dma(void){
    REG(dma_reg)=1u<<31;
    if(wait_bit(dma_reg,1u<<31,0,1000))return -110;
    REG(dma_reg+0x20)=7;
    return 0;
}
int pi_audio_init(uint32_t mask){
    /* Do not alter clock/HDMI registers when firmware is in DVI mode or
       when the emulator has no HDMI packet generator. */
    if(!(REG(HDMI+0xa0)&HDMI_PACKETS))return -19;
    uint32_t div=(REG(CM+0x8c)>>4)&0xfff;
    uint32_t pllh=REG(CM+0x1960),p=(pllh>>12)&7;
    if(!div||!p)return -19;
    uint32_t hsm=(uint32_t)(500000000ull*256/div);
    uint64_t pll=((uint64_t)(pllh&1023)<<20)|(REG(CM+0x1a60)&0xfffff);
    if(REG(CM+0x1074)&(1u<<11))pll*=2;
    uint32_t pixel=(uint32_t)((19200000ull*pll/p)>>20)/10;
    if(hsm<48000||hsm>500000000||pixel<25000000||pixel>162000000)return -19;
    uint32_t ratio=pi_mai_ratio(hsm);if(!ratio)return -19;
    for(channel=7;channel<15;channel++)
        if((mask&(1u<<channel))&&!(REG(DMA+channel*0x100)&DMA_ACTIVE))break;
    if(channel==15)return -19;
    dma_reg=DMA+channel*0x100;
    REG(DMA_ENABLE)|=1u<<channel;
    if(reset_dma())return -5;
    REG(HD+0x14)=MAI_RESET;
    REG(HD+0x2c)=ratio;
    REG(HD+0x1c)=(2u<<16)|(9u<<8);
    REG(HD+0x18)=0x10101010;
    REG(HDMI+0x94)=(1u<<26)|(1u<<27)|3u;
    REG(HDMI+0x90)=8;
    REG(HDMI+0x9c)=(1u<<29)|(1u<<24)|(15u<<10)|3u;
    REG(HDMI+0xa8)=(1u<<24)|6144u;
    REG(HDMI+0xac)=pixel/1000;REG(HDMI+0xb0)=pixel/1000;
    REG(HDMI+0xa0)&=~AUDIO_PACKET;
    if(wait_bit(HDMI+0xa4,AUDIO_PACKET,0,100000))return -5;
    REG(HDMI+0x490)=0x0a0184;REG(HDMI+0x494)=0x0170;
    for(unsigned a=0x498;a<=0x4b0;a+=4)REG(HDMI+a)=0;
    REG(HDMI+0xa0)|=AUDIO_PACKET;
    if(wait_bit(HDMI+0xa4,AUDIO_PACKET,1,100000)){REG(HDMI+0xa0)&=~AUDIO_PACKET;return -5;}
    ready=1;
    printf("[PI-AUDIO] HDMI MAI 48000 Hz stereo S16LE, DMA%u, pixel=%u HSM=%u\n",channel,pixel,hsm);
    return 0;
}
int pi_audio_status(void){return failed?-5:ready?1:-19;}
int pi_audio_submit(const int16_t *pcm){
    if(!ready||failed)return pi_audio_status();
    if(cancel||count==NBUF)return -11;
    unsigned slot=(head+count)%NBUF;
    for(unsigned i=0;i<VM_AUDIO_FRAMES;i++){
        samples[slot][i*2]=pi_iec958(pcm[i*2],frame);
        samples[slot][i*2+1]=pi_iec958(pcm[i*2+1],frame);
        if(++frame==192)frame=0;
    }
    count++;return 0;
}
void pi_audio_cancel(void){if(ready)cancel=1;}
void pi_audio_service(void){
    if(!ready||failed)return;
    if(cancel){
        mute();if(reset_dma()){failed=1;return;}
        head=count=active=frame=0;cancel=0;return;
    }
    uint32_t cs=REG(dma_reg);
    if(cs&DMA_ERROR){mute();reset_dma();failed=1;return;}
    if(active && !(cs&DMA_ACTIVE)){
        head=(head+active)%NBUF;count-=active;active=0;
        REG(dma_reg)=6;
    }
    if(active||!count)return;
    /* Publish a complete immutable chain; queued slots cannot be reused
       until DMA reports completion. No interrupt handler needed. */
    active=count;
    for(unsigned i=0;i<active;i++){
        unsigned slot=(head+i)%NBUF,next=(slot+1)%NBUF;
        cb[slot]=(struct audio_cb){.ti=(1u<<3)|(1u<<6)|(1u<<8)|(17u<<16)|(1u<<26),
            .src=bus(samples[slot]),.dst=0x7e808020u,.len=sizeof(samples[slot]),.next=i+1<active?bus(&cb[next]):0};
        clean(samples[slot],sizeof(samples[slot]));clean(&cb[slot],sizeof(cb[slot]));
    }
    if(!playing){REG(HDMI+0x2c4)&=~(1u<<25);REG(HD+0x14)=MAI_ENABLE;playing=1;}
    REG(dma_reg+4)=bus(&cb[head]);asm volatile("dsb sy":::"memory");
    REG(dma_reg)=0x00770001;
}
void pi_audio_shutdown(void){
    if(!ready)return;
    mute();reset_dma();
    REG(HDMI+0xa0)&=~AUDIO_PACKET;
    ready=0;
}
