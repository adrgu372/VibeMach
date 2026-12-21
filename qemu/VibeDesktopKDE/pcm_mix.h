/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VIBE_PCM_MIX_H
#define VIBE_PCM_MIX_H
#include <stdint.h>
static int16_t pcm_mix_sample(int16_t music,int16_t effects,unsigned music_vol,unsigned effects_vol,unsigned master){int32_t v=((int32_t)music*(int32_t)music_vol+(int32_t)effects*(int32_t)effects_vol)/100;v=v*(int32_t)master/100;return (int16_t)(v>32767?32767:v<-32768?-32768:v);}
#endif
