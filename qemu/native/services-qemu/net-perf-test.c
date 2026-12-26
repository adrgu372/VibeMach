/* SPDX-License-Identifier: GPL-3.0-only */
/* Deterministic peer model: test the actual TCP/FD code without QEMU. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "abi/posix_calls.h"
#include "net-fd.h"
#define LOCAL VM_IPV4(10,0,2,15)
#define PEER VM_IPV4(10,0,2,2)
#define TOTAL (1024u*1024u)
static struct vn_net n;
static uint8_t last_frame[VN_FRAME];
static unsigned emitted;
static int emit(void *ctx,const uint8_t *frame,unsigned length){
    (void)ctx;assert(length<=VN_FRAME&&length>=60);
    memcpy(last_frame,frame,length);emitted++;return 0;
}
static void setup(void){
    const uint8_t mac[6]={2,0,0,0,0,15},peer[6]={2,0,0,0,0,2};
    vn_init(&n,mac,LOCAL,VM_IPV4(255,255,255,0),PEER,emit,0);
    struct vn_neighbor *a=vn_new_neighbor(&n,PEER);
    memcpy(a->mac,peer,6);a->valid=1;a->pending=0;
}
static int packet(unsigned src,unsigned dst,unsigned flags,uint32_t seq,uint32_t ack,
                  unsigned mss,const uint8_t *data,unsigned len){
    uint8_t t[VN_FRAME]={0};unsigned hdr=mss?24:20;
    assert(hdr+len<=sizeof t);
    vn_w16(t,src);vn_w16(t+2,dst);vn_w32(t+4,seq);vn_w32(t+8,ack);
    t[12]=(uint8_t)(hdr/4*16);t[13]=(uint8_t)flags;vn_w16(t+14,65535);
    if(mss){t[20]=2;t[21]=4;vn_w16(t+22,mss);}
    if(len)memcpy(t+hdr,data,len);
    vn_w16(t+16,vn_checksum(vn_sum(vn_pseudo(PEER,LOCAL,6,hdr+len),t,hdr+len)));
    return vt_receive(&n,PEER,t,hdr+len);
}
static unsigned expected_mss(unsigned mss){
    if(!mss)return 536;
#ifdef BASELINE
    return mss<536?mss:536;
#else
    return mss<VM_TCP_IO_MAX?mss:VM_TCP_IO_MAX;
#endif
}
static struct vn_tcp *open_conn(struct nf_socket *f,unsigned mss){
    *f=(struct nf_socket){.refs=1,.type=1,.owner=3};
    struct vm_net_addr remote={PEER,443,0};
    assert(nf_connect(f,&n,remote,0xffffff00u,7)==-115);
    struct vn_tcp *s=vt_socket(&n,3,f->handle);assert(s);
    vt_poll(&n,n.tcp_now);assert(last_frame[47]==VT_SYN);
    assert(vn_u16(last_frame+48)==VN_TCP_RX&&vn_u16(last_frame+56)==VM_TCP_IO_MAX);
    assert(!packet(s->remote,s->local,VT_SYN|VT_ACK,0xffffff80u,s->next,mss,0,0));
    assert(s->state==VT_OPEN&&s->mss==expected_mss(mss));
    vt_poll(&n,n.tcp_now);
    return s;
}
static void test_mss(void){
    const unsigned variants[]={0,256,536,1000,1200,1460,65535};
    for(unsigned i=0;i<sizeof(variants)/sizeof(*variants);i++){
        setup();struct nf_socket f;
        struct vn_tcp *s=open_conn(&f,variants[i]);
        uint8_t bytes[VM_TCP_IO_MAX]={0};
        unsigned limit=expected_mss(variants[i]);
        assert(nf_io(&f,&n,bytes,sizeof bytes,VM_SOCK_SEND,0,0,0,0)==(int)limit);
        vt_poll(&n,n.tcp_now);assert(s->txlen==limit);
        assert(!packet(s->remote,s->local,VT_ACK,s->rcv,s->next,0,0,0));
        assert(!s->pending);vt_close_owner(&n,3);
        /* Listen path must negotiate identically. */
        setup();n.iss_pool[0]=42;n.iss_count=1;
        int64_t listener=vt_listen(&n,3,8080);assert(listener>0);
        assert(!packet(50000,8080,VT_SYN,12,0,variants[i],0,0));
        s=&n.tcp[0];assert(s->state==VT_SYN_RCVD&&s->mss==limit);
        vt_poll(&n,n.tcp_now);
        assert(!packet(50000,8080,VT_ACK,13,s->next,0,0,0));
        assert(vt_accept(&n,3,(uint64_t)listener)>0);
        vn_close_owner(&n,3);
    }
#ifndef BASELINE
    uint8_t opts[24]={0};unsigned mss=VM_TCP_IO_MAX;
    opts[20]=2;opts[21]=4;assert(vt_options(opts,24,&mss)==-22); /* zero MSS */
    opts[21]=3;assert(vt_options(opts,24,&mss)==-22);
#endif
}
static unsigned char pattern(unsigned off){return (unsigned char)((off*17u+(off>>8))&255u);}
static void test_bulk(void){
    setup();struct nf_socket f;struct vn_tcp *s=open_conn(&f,1460);
    s->head=VN_TCP_RX-513; /* force wrap across both read/write spans */
    uint8_t payload[VM_TCP_IO_MAX],out[VM_SOCKET_IO_MAX],peek[VM_SOCKET_IO_MAX];
    unsigned written=0,read=0,reads=0,windows=0;
    while(read<TOTAL){
        while(written<TOTAL&&vt_window(s)){
            unsigned count=TOTAL-written;
            if(count>sizeof payload)count=sizeof payload;
            if(count>vt_window(s))count=vt_window(s);
            for(unsigned i=0;i<count;i++)payload[i]=pattern(written+i);
            assert(!packet(s->remote,s->local,VT_ACK,s->rcv,s->una,0,payload,count));
            written+=count;
        }
        windows++;assert(s->count&&s->count<=VN_TCP_RX);
        vt_poll(&n,n.tcp_now);
        assert(vn_u16(last_frame+48)==vt_window(s));
        unsigned old_count=s->count,old_head=s->head;
        int pr=nf_io(&f,&n,peek,sizeof peek,VM_SOCK_RECV,VM_MSG_PEEK,0,0,0);
        assert(pr>0&&s->count==old_count&&s->head==old_head);
        while(s->count){
            int rc=nf_io(&f,&n,out,sizeof out,VM_SOCK_RECV,0,0,0,0);
            assert(rc>0&&rc<=(int)sizeof out);
            if(old_count==s->count+(unsigned)rc)assert(rc==pr&&!memcmp(out,peek,(size_t)rc));
            for(int i=0;i<rc;i++)assert(out[i]==pattern(read+(unsigned)i));
            read+=(unsigned)rc;reads++;
        }
        assert(vt_window(s)==VN_TCP_RX);
        vt_poll(&n,n.tcp_now);assert(vn_u16(last_frame+48)==VN_TCP_RX);
    }
    assert(read==TOTAL&&written==TOTAL);
    assert(vt_read(&n,3,f.handle,out,VM_TCP_IO_MAX+1)==-22);
    assert(!packet(s->remote,s->local,VT_FIN|VT_ACK,s->rcv,s->una,0,0,0));
    assert(nf_io(&f,&n,out,sizeof out,VM_SOCK_RECV,0,0,0,0)==0);
    nf_drop(&f,&n);
    printf("[NET-PERF] window=%u MSS=%u bytes=%u FD_reads=%u window_rounds=%u\n",
           VN_TCP_RX,expected_mss(1460),read,reads,windows);
#ifdef BASELINE
    assert(reads==1024&&windows==256);
#else
    assert(reads==256&&windows==64);
#endif
}
int main(void){
    test_mss();test_bulk();
    puts("[NET-PERF] PASS active/passive MSS, wraparound, checksums, peek, bounded reads, zero window/reopen, FIN, raw ABI limit");
    return 0;
}
