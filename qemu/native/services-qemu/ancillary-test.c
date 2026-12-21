/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "posix-fd.h"
static struct pf_state pf;
static struct sv_state sv;
static struct vf_table t[2];
static struct vp_pool pool;
static uint16_t refs[64];
static uint8_t frames[64*VP_SIZE] __attribute__((aligned(VP_SIZE)));
static uint8_t buf[8];
static int32_t received[VM_SCM_FDS];
static unsigned n,flags;
static int receive(unsigned fd,unsigned cap,unsigned control,unsigned peek){
    n=cap;flags=0;
    return pf_recv_rights(&pf,&sv,&t[1],1,t[1].fd[fd].node,buf,sizeof(buf),peek,control,received,&n,1,&flags);
}
int main(void){
    vp_init(&pool,refs,64,(uint64_t)(uintptr_t)frames);sv.mem_pool=&pool;
    unsigned s[2],other[2];assert(!sv_socketpair(&sv,&t[0],s));
    unsigned a=s[0],b=s[1],node=t[0].fd[a].node;
    assert(pf_dup(&pf,&sv,&t[0],&t[1],0,1,b,b,0)==(int)b);
    pf_close(&pf,&sv,&t[0],0,b);
    int m=sv_memfd(&sv,&t[0]);assert(m>=0);
    struct sm_file *mem=sv_memory_get(&sv,t[0].fd[m].node);
    assert(!sm_resize(mem,&pool,VP_SIZE+17)&&pool.used==2);
    assert(sm_resize(mem,&pool,1)==-95);
    memcpy(buf,"hello!",6);assert(sm_io(mem,&pool,VP_SIZE-3,buf,6,1)==6);
    memset(buf,0,sizeof(buf));assert(sm_io(mem,&pool,VP_SIZE-3,buf,6,0)==6&&!memcmp(buf,"hello!",6));
    /* Sender can close descriptor immediately; in-flight OFD and backing
       survive until receiver consumes the attachment or closes channel. */
    int32_t sendfd=m;
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"X",1,&sendfd,1)==1);
    assert(mem->refs==2);pf_close(&pf,&sv,&t[0],0,(unsigned)m);assert(mem->refs==1);
    assert(receive(b,8,1,1)==-95&&mem->refs==1);
    assert(receive(b,8,1,0)==1&&buf[0]=='X'&&n==1&&!flags);
    unsigned fd=(unsigned)received[0];
    assert(pf_fcntl(&pf,&sv,&t[1],1,fd,VM_F_GETFD,0)==1);
    assert(sv_memory_get(&sv,t[1].fd[fd].node)==mem);
    assert(sm_io(mem,&pool,VP_SIZE-3,buf,6,0)==6&&!memcmp(buf,"hello!",6));
    unsigned held_frame=mem->frame[0];assert(!vp_ref(&pool,held_frame));
    pf_close(&pf,&sv,&t[1],1,fd);assert(!mem->refs&&pool.used==1);
    assert(!vp_put(&pool,held_frame)&&pool.used==0);

    /* Socket handle passing and cycle rejection. */
    assert(!sv_socketpair(&sv,&t[0],other));
    sendfd=(int32_t)other[0];
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"A",1,&sendfd,1)==1);
    int32_t cycle=(int32_t)a;
    assert(pf_send_rights(&pf,&sv,&t[0],0,t[0].fd[other[1]].node,(const uint8_t*)"C",1,&cycle,1)==-40);
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"C",1,&cycle,1)==-40);
    pf_close(&pf,&sv,&t[0],0,other[0]);
    assert(receive(b,8,1,0)==1&&n==1);
    fd=(unsigned)received[0];unsigned remote=t[1].fd[fd].node;
    assert(sv_stream_write(&sv,t[0].fd[other[1]].node,(const uint8_t*)"Z",1)==1);
    assert(sv_stream_read(&sv,remote,buf,1)==1&&buf[0]=='Z');
    pf_close(&pf,&sv,&t[1],1,fd);pf_close(&pf,&sv,&t[0],0,other[1]);

    /* Stream ordering, truncation and discarded attachments. */
    m=sv_memfd(&sv,&t[0]);assert(m>=0);mem=sv_memory_get(&sv,t[0].fd[m].node);
    assert(!sm_resize(mem,&pool,64));sendfd=m;
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"pre",3,0,0)==3);
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"b",1,&sendfd,1)==1);
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"c",1,&sendfd,1)==1);
    assert(mem->refs==3);
    assert(receive(b,8,1,0)==3&&!n&&!memcmp(buf,"pre",3));
    assert(receive(b,0,1,0)==1&&!n&&flags==VM_MSG_CTRUNC&&buf[0]=='b');
    assert(receive(b,0,0,0)==1&&mem->refs==1&&buf[0]=='c');
    for(unsigned j=0;j<PF_ANC_SLOTS;j++)assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"x",1,&sendfd,1)==1);
    assert(pf_send_rights(&pf,&sv,&t[0],0,node,(const uint8_t*)"x",1,&sendfd,1)==-11);
    pf_close(&pf,&sv,&t[0],0,(unsigned)m);
    pf_close(&pf,&sv,&t[1],1,b); /* cleanup cascades into queued objects */
    assert(!mem->refs&&!pool.used);
    pf_close_all(&pf,&sv,&t[0],0);
    for(unsigned j=0;j<PF_COUNT;j++)assert(!pf.ofd[j].refs);
    for(unsigned j=0;j<SL_PAIRS;j++)assert(!sv.sockets[j].refs[0]&&!sv.sockets[j].refs[1]&&!pf.anc[j][0].count&&!pf.anc[j][1].count);
    puts("[HOST SCM] PASS transferred memory and socket references, mmap frame lifetime, stream marker ordering, truncation, cycle prevention, queue full and close cleanup");
}
