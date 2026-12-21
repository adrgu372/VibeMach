/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "signal-queue.h"
int main(void){
    struct vx_pending p={0},a={0},b={0};struct vx_info info={0};
    assert(vx_push(&p,0,9,0,0)==-22&&vx_push(&p,65,9,0,0)==-22);
    assert(!vx_push(&p,10,9,0,1)&&!vx_push(&p,10,8,0,2)&&p.count==1);
    assert(!vx_take_combined(&a,&p,0,&info)&&p.count==1);
    assert(vx_take_combined(&b,&p,VX_BIT(10),&info)==10&&info.pid==9&&info.uid==1000&&info.value==1&&!p.bits);
    assert(!vx_push(&a,12,1,-6,0)&&!vx_take_combined(&b,&p,~UINT64_C(0),&info));
    assert(vx_take_combined(&a,&p,~UINT64_C(0),&info)==12&&info.code==-6);
    for(unsigned i=0;i<33;i++)assert(!vx_push(&p,64,1,-1,i));
    assert(vx_push(&p,64,1,-1,33)==-11);
    for(unsigned n=1;n<32;n++)assert(!vx_push(&p,n,1,0,0));
    assert(p.count==64&&p.bits&VX_BIT(64));
    vx_clear(&p,~VX_BIT(64));assert(p.count==33);
    for(unsigned i=0;i<33;i++)assert(vx_take(&p,VX_BIT(64),&info)==64&&info.value==i);
    assert(!p.count&&!p.bits);
    puts("[HOST SIGNAL] PASS pending isolation, cross-thread process consumption, coalescing, RT FIFO, saturation and discard");
}
