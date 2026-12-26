#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -d VibeMach-0.7-preview/VibeMach-0.6.1 ]]; then cd VibeMach-0.7-preview/VibeMach-0.6.1; fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
pi=source/qemu/ports/pi
k=source/qemu/native/services-qemu
# Drive the actual queue with a simulated current descriptor and timer.
sed -e '/^#define REG(a)/c static uint32_t regs[8];\n#define REG(a) regs[((a)>>2)\&7]' \
    -e '/^static void clean(/,/^}/c static void clean(const void *p,unsigned n){(void)p;(void)n;}' \
    -e 's/asm volatile("dsb sy":::"memory");//g' "$pi/pi-audio.c" > "$tmp/sim.c"
cat >> "$tmp/sim.c" <<'C'
#undef printf
#include <stdio.h>
#include <assert.h>
static uint32_t us;
uint32_t hal_get_time_us(void){return us;}
int vm_pi_log(const char *fmt,...){(void)fmt;return 0;}
int main(void){
    int16_t input[NSAMPLES]={0};
    ready=playing=1;
    unsigned submitted=0,played=0,starts=0;
    for(unsigned tick=0;tick<6000 && played<5000;tick++){
        if(tick%8==0){
            while(submitted<5000){
                input[0]=(int16_t)(submitted+1);
                int r=pi_audio_submit(input);
                if(r){assert(r==-11);break;}
                submitted++;
            }
        }
        unsigned previous=REG(dma_reg)&DMA_ACTIVE;
        pi_audio_service();
        if(!(REG(dma_reg)&DMA_ACTIVE))break;
        starts+=!previous;
        unsigned slot=0;
        while(slot<NBUF&&bus(&cb[slot])!=REG(dma_reg+4))slot++;
        assert(slot<NBUF);
        assert(samples[slot][0]==pi_iec958((int16_t)(played+1),(played*VM_AUDIO_FRAMES)%192));
        played++;us+=10000;
        REG(dma_reg+4)=cb[slot].next;
        if(!cb[slot].next)REG(dma_reg)=0;
    }
    pi_audio_service();
    assert(starts==1&&played==5000&&!count&&!active);
    assert(!pi_audio_submit(input));pi_audio_service();assert(!active);
    us+=60001;pi_audio_service();assert(active==1);
    puts("PASS 5000 periods in order, single DMA start, drain and short clip");
}
C
cc -std=gnu11 -O2 -I"$pi" -I"$k" "$tmp/sim.c" -o "$tmp/sim"
"$tmp/sim"
