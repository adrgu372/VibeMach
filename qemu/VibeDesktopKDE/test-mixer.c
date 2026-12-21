/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "pcm_mix.h"
int main(void){assert(pcm_mix_sample(10000,5000,100,100,100)==15000);assert(pcm_mix_sample(10000,5000,50,20,50)==3000);assert(pcm_mix_sample(32767,32767,100,100,100)==32767);assert(pcm_mix_sample(-32768,-32768,100,100,100)==-32768);assert(pcm_mix_sample(32767,-32768,100,100,100)==-1);assert(!pcm_mix_sample(30000,30000,100,100,0));puts("[MIXER] PASS independent music/effects gain, master/mute, signed saturation and cancellation");}
