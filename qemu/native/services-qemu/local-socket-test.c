/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "posix-fd.h"

static struct sv_state sv;
static struct pf_state pf;
static struct vf_table t[2];
static unsigned char in[SL_CAP],out[SL_CAP];
int main(void){
    unsigned f[2];
    assert(sv_socketpair(&sv,&t[0],f)==0);
    unsigned a=f[0],b=f[1],na=t[0].fd[a].node,nb=t[0].fd[b].node;
    struct sl_pair *p=sv_socket_get(&sv,na);
    assert(p&&p==sv_socket_get(&sv,nb));
    assert(sv_stream_read(&sv,na,out,1)==-11);
    assert(pf_stream_poll(&sv,&t[0].fd[a])==VM_POLLOUT);
    assert(sv_stream_write(&sv,na,(const unsigned char*)"hello",5)==5);
    assert((pf_stream_poll(&sv,&t[0].fd[b])&VM_POLLIN));
    assert(sl_read(p,1,out,3,1)==3&&!memcmp(out,"hel",3));
    assert(sv_stream_read(&sv,nb,out,5)==5&&!memcmp(out,"hello",5));
    assert(sv_stream_write(&sv,nb,(const unsigned char*)"OK",2)==2);
    assert(sv_stream_read(&sv,na,out,2)==2&&!memcmp(out,"OK",2));

    /* Full buffer, short write, wraparound, order and readiness. */
    for(unsigned i=0;i<SL_CAP;i++)in[i]=(unsigned char)(i*13u);
    assert(sl_write(p,0,in,SL_CAP)==SL_CAP);
    assert(!(sl_poll(p,0)&VM_POLLOUT));
    assert(sl_write(p,0,in,1)==-11);
    assert(sl_read(p,1,out,3,0)==3&&!memcmp(out,in,3));
    assert(sl_poll(p,0)&VM_POLLOUT);
    assert(sl_write(p,0,in,6)==3);
    assert(sl_read(p,1,out,SL_CAP,0)==SL_CAP);
    assert(!memcmp(out,in+3,SL_CAP-3)&&!memcmp(out+SL_CAP-3,in,3));
    assert(sl_read(p,1,out,1,0)==-11);

    /* fork/dup shares open descriptions, shutdown applies to all duplicates. */
    assert(pf_fcntl(&pf,&sv,&t[0],0,a,VM_F_SETFL,VM_FL_NONBLOCK)==0);
    assert(pf_dup(&pf,&sv,&t[0],&t[1],0,1,a,a,1)==(int)a);
    assert(p->refs[0]==2);
    assert(pf_fcntl(&pf,&sv,&t[1],1,a,VM_F_GETFL,0)==(2|VM_FL_NONBLOCK));
    assert(pf_fcntl(&pf,&sv,&t[1],1,a,VM_F_GETFD,0)==1);
    pf_exec(&pf,&sv,&t[1],1);
    assert(p->refs[0]==1&&!t[1].fd[a].node);
    assert(pf_dup(&pf,&sv,&t[0],&t[1],0,1,a,a,0)==(int)a);
    pf_close(&pf,&sv,&t[0],0,a);
    assert(p->refs[0]==1&&sv_stream_read(&sv,nb,out,1)==-11);
    assert(sv_stream_write(&sv,na,in,7)==7);
    assert(sl_shutdown(p,0,9)==-22);
    assert(sl_shutdown(p,0,VM_SHUT_WR)==0);
    assert((sl_poll(p,1)&(VM_POLLIN|VM_POLLRDHUP))==(VM_POLLIN|VM_POLLRDHUP));
    assert(sl_write(p,0,in,1)==-32);
    assert(sl_read(p,1,out,7,0)==7&&!memcmp(out,in,7));
    assert(sl_read(p,1,out,1,0)==0);
    assert(sl_write(p,1,in,4)==4&&sl_read(p,0,out,4,0)==4);
    assert(sl_shutdown(p,0,VM_SHUT_RD)==0);
    assert(sl_write(p,1,in,1)==-32);
    pf_close(&pf,&sv,&t[1],1,a);
    assert(sl_poll(p,1)&VM_POLLHUP);
    pf_close(&pf,&sv,&t[0],0,b);
    assert(!p->refs[0]&&!p->refs[1]&&!p->input[0].count&&!p->input[1].count);

    /* Exhaust pairs across descriptor tables without allocating partial fds. */
    for(unsigned i=0;i<SL_PAIRS;i++)assert(sv_socketpair(&sv,&t[0],f)==0);
    assert(sv_socketpair(&sv,&t[0],f)==(VF_FDS==2*SL_PAIRS?-24:-23));
    assert(sv_socketpair(&sv,&t[1],f)==-23&&!t[1].fd[0].node&&!t[1].fd[1].node);
    pf_close_all(&pf,&sv,&t[0],0);
    assert(sv_socketpair(&sv,&t[0],f)==0);
    assert(sv_stream_read(&sv,t[0].fd[f[1]].node,out,1)==-11);
    pf_close_all(&pf,&sv,&t[0],0);
    for(unsigned i=0;i<SL_PAIRS;i++)assert(!sv.sockets[i].refs[0]&&!sv.sockets[i].refs[1]);
    puts("[HOST SOCKET] PASS full-duplex, peek, wrap, backpressure, fork refs, shared flags, shutdown, EOF, exhaustion and cleanup");
}
