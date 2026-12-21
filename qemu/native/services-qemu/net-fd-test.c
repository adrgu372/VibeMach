/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "posix-fd.h"
static struct pf_state pf;
static struct sv_state sv;
static struct vf_table t[2];
static struct vn_net net;
static unsigned sends;
static int emit(void *ctx,const uint8_t *data,unsigned len){(void)ctx;assert(data&&len>=60);sends++;return 0;}
int main(void){
    const uint8_t mac[6]={2,1,2,3,4,5};
    uint32_t host=VM_IPV4(10,0,2,2);
    vn_init(&net,mac,VM_IPV4(10,0,2,15),VM_IPV4(255,255,255,0),host,emit,0);sv.net=&net;
    int fd=sv_netfd(&sv,&t[0],1);assert(fd>=0);
    struct nf_socket *f=sv_netfd_get(&sv,t[0].fd[fd].node);
    assert(nf_option(f,&net,VM_SOCK_TYPE)==1&&nf_option(f,&net,VM_SOCK_DOMAIN)==2&&nf_option(f,&net,VM_SOCK_PROTOCOL)==6);
    struct vm_net_addr address={host,8080,0};
    assert(nf_connect(f,&net,address,0x12345678,123)==-115);
    assert(!nf_poll(f,&net)&&nf_connect(f,&net,address,0,0)==-114);
    struct vn_tcp *s=vt_socket(&net,f->owner,f->handle);assert(s&&f->owner>=NF_OWNER_BASE);
    /* Native TCP handshake is covered independently by tcp-test.c; here
       drive the descriptor state machine through its resulting states. */
    s->state=VT_OPEN;s->pending=0;s->peer_window=2048;s->mss=536;
    assert(nf_poll(f,&net)&VM_POLLOUT);
    uint8_t b[16]="OK";
    assert(nf_io(f,&net,b,2,VM_SOCK_SEND,0,0,0,0)==2);
    assert(!(nf_poll(f,&net)&VM_POLLOUT)&&nf_io(f,&net,b,2,VM_SOCK_SEND,0,0,0,0)==-11);
    s->pending=0;s->count=3;s->head=0;memcpy(s->rx,"abc",3);
    assert(nf_poll(f,&net)&VM_POLLIN);
    assert(nf_io(f,&net,b,2,VM_SOCK_RECV,VM_MSG_PEEK,0,0,0)==2&&!memcmp(b,"ab",2)&&s->count==3);
    assert(nf_io(f,&net,b,3,VM_SOCK_RECV,0,0,0,0)==3&&!memcmp(b,"abc",3)&&!s->count);
    assert(pf_dup(&pf,&sv,&t[0],&t[1],0,1,(unsigned)fd,(unsigned)fd,1)==fd&&f->refs==2);
    vn_close_owner(&net,0);assert(vt_socket(&net,f->owner,f->handle)==s);
    pf_close(&pf,&sv,&t[0],0,(unsigned)fd);assert(f->refs==1);
    vt_fail(s,-104);assert((nf_poll(f,&net)&(VM_POLLERR|VM_POLLOUT))==(VM_POLLERR|VM_POLLOUT));
    assert(nf_option(f,&net,VM_SOCK_ERROR)==104&&nf_option(f,&net,VM_SOCK_ERROR)==0);
    pf_close(&pf,&sv,&t[1],1,(unsigned)fd);assert(!f->refs&&!s->state);
    /* UDP bind/connect, packet atomicity, source address, peek/truncation. */
    fd=sv_netfd(&sv,&t[0],2);assert(fd>=0);f=sv_netfd_get(&sv,t[0].fd[fd].node);
    assert(!nf_bind(f,&net,(struct vm_net_addr){0}));
    struct vn_socket *udp=vn_socket(&net,f->owner,f->handle);assert(udp&&udp->port>=49152);
    net.arp[0]=(struct vn_neighbor){.ip=host,.mac={2,0,0,0,0,2},.valid=1};
    assert(nf_io(f,&net,b,VM_UDP_MAX+1,VM_SOCK_SEND,0,&address,1,0)==-90);
    assert(nf_io(f,&net,b,2,VM_SOCK_SEND,0,&address,1,0)==2&&sends);
    udp->packets[0]=(struct vm_udp_packet){.address=host,.port=53,.length=4,.bytes={'t','e','s','t'}};udp->count=1;
    struct vm_net_addr peer;unsigned flags;
    assert(nf_poll(f,&net)&VM_POLLIN);
    assert(nf_io(f,&net,b,2,VM_SOCK_RECV,VM_MSG_PEEK,&peer,1,&flags)==2&&flags==VM_MSG_TRUNC&&udp->count==1&&peer.port==53&&!memcmp(b,"te",2));
    assert(nf_io(f,&net,b,4,VM_SOCK_RECV,0,&peer,1,&flags)==4&&!flags&&!udp->count&&!memcmp(b,"test",4));
    assert(!nf_connect(f,&net,address,0,0));
    udp->packets[udp->head]=(struct vm_udp_packet){.address=host,.port=53,.length=1};udp->count=1;
    assert(!(nf_poll(f,&net)&VM_POLLIN)&&nf_io(f,&net,b,1,VM_SOCK_RECV,0,&peer,0,&flags)==-11);
    pf_close(&pf,&sv,&t[0],0,(unsigned)fd);assert(!udp->owner&&!f->refs);
    /* Listener and accepted child transfer native handle ownership. */
    fd=sv_netfd(&sv,&t[0],1);assert(fd>=0);f=sv_netfd_get(&sv,t[0].fd[fd].node);
    assert(!nf_bind(f,&net,(struct vm_net_addr){0,8080,0})&&!nf_listen(f,&net));
    struct vn_listener *l=vt_listener(&net,f->owner,f->handle);assert(l);
    s=&net.tcp[0];vt_reset(s);s->generation++;s->owner=f->owner+1;s->parent=(unsigned)(l-net.listeners)+1;s->state=VT_OPEN;s->remote=6000;s->address=host;s->local=8080;
    assert(nf_poll(f,&net)&VM_POLLIN);
    int ac=sv_netfd(&sv,&t[0],1);assert(ac>=0);struct nf_socket *accepted=sv_netfd_get(&sv,t[0].fd[ac].node);
    assert(!nf_accept(f,accepted,&net)&&s->owner==accepted->owner+1&&accepted->peer.port==6000);
    pf_close(&pf,&sv,&t[0],0,(unsigned)fd);assert(vt_socket(&net,accepted->owner,accepted->handle)==s);
    pf_close(&pf,&sv,&t[0],0,(unsigned)ac);
    puts("[HOST NETFD] PASS TCP connect/poll/error, shared FD ownership, UDP atomicity/source/peek/truncation, listen/accept lifetimes");
}
