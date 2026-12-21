/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "local-socket.h"
static struct sl_pair pair[SL_PAIRS];
int main(void){
    struct vm_peercred a={30,1000,1000},b={40,1000,1000},c;
    struct vm_local_addr addr={.length=5,.name={0,'p','e','e','r'}};
    sl_init(&pair[0]);pair[0].mode=SL_NEW;pair[0].refs[1]=0;
    assert(!sl_bind(pair,0,&addr)&&!sl_listen(&pair[0],4));pair[0].identity[0]=a;
    sl_init(&pair[1]);pair[1].mode=SL_NEW;pair[1].refs[1]=0;
    assert(sl_peercred(&pair[1],0,&c)==-107);
    assert(!sl_connect_cred(pair,1,&addr,b)&&sl_take(&pair[0])==1);
    assert(!sl_peercred(&pair[1],0,&c)&&c.pid==30&&c.uid==1000&&c.gid==1000);
    assert(!sl_peercred(&pair[1],1,&c)&&c.pid==40);
    pair[0].identity[0].pid=31;
    assert(!sl_peercred(&pair[1],0,&c)&&c.pid==30);
    assert(!sl_ref(&pair[1],0));sl_drop(&pair[1],0);sl_drop(&pair[1],1);
    assert(!sl_peercred(&pair[1],0,&c)&&c.pid==30);
    sl_drop(&pair[1],0);sl_init(&pair[1]);
    assert(!pair[1].identity[0].pid&&!pair[1].identity[1].pid);
    puts("[HOST IPC] PASS SO_PEERCRED connection snapshots, descriptor lifetime and reset");
}
