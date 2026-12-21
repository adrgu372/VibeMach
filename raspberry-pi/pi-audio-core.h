#ifndef VM_PI_AUDIO_CORE_H
#define VM_PI_AUDIO_CORE_H
#include <stdint.h>
/* HDMI MAI consumes IEC 60958 subframes, with hardware B-frame detection. */
static inline uint32_t pi_iec958(int16_t sample,unsigned frame){
    static const uint8_t status[5]={4,0,0,2,0xdb};
    uint32_t word=(uint32_t)(uint16_t)sample<<12;
    if(frame<40 && ((status[frame/8]>>(frame%8))&1))word|=1u<<30;
    uint32_t parity=word;
    parity^=parity>>16;parity^=parity>>8;parity^=parity>>4;
    if((0x6996u>>(parity&15))&1)word|=1u<<31;
    return word|(frame==0?15u:0);
}
static inline uint32_t pi_mai_ratio(uint32_t clock){
    uint32_t bestn=0,bestd=1;uint64_t best=UINT64_MAX;
    for(uint32_t d=1;d<=256;d++){
        uint64_t x=(uint64_t)clock*d;uint32_t n=(uint32_t)((x+24000)/48000);
        if(!n||n>0xffffff)continue;
        uint64_t y=(uint64_t)n*48000,err=x>y?x-y:y-x;
        if(best==UINT64_MAX||err*bestd<best*d){best=err;bestn=n;bestd=d;}
        if(!err)break;
    }
    return bestn?(bestn<<8)|(bestd-1):0;
}
#endif
