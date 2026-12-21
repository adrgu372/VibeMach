/* SPDX-License-Identifier: GPL-3.0-only */
#include "bridge.h"
#include "abi/file_calls.h"
#include "abi/vm_calls.h"
#include "abi/process_calls.h"
#include "abi/vm_time.h"
#include "abi/posix_calls.h"
#include "abi/socket_calls.h"
#include "abi/network_calls.h"
#include "abi/futex_calls.h"
#include "abi/thread_calls.h"
#include "abi/event_calls.h"
#include "abi/local_calls.h"
#include "abi/spawn_calls.h"
#include "abi/unix_calls.h"
#include <limits.h>

#ifndef VM_MUSL_HOST_TEST
__attribute__((noinline)) long vm_musl_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){
    register uint64_t x0 __asm__("x0")=a,x1 __asm__("x1")=b,x2 __asm__("x2")=c,x8 __asm__("x8")=n;
    __asm__ volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory","cc");
    return (long)x0;
}
#endif
#define N vm_musl_native
#define PTR(p) ((uint64_t)(uintptr_t)(p))
#define AT_CWD (-100L)
#define AT_SYMLINK_NOFOLLOW 0x100L
#define AT_REMOVEDIR 0x200L
#define AT_EMPTY_PATH 0x1000L
#define AT_NO_AUTOMOUNT 0x800L
#define O_CREAT 0100L
#define O_EXCL 0200L
#define O_NOCTTY 0400L
#define O_TRUNC 01000L
#define O_APPEND 02000L
#define O_NONBLOCK 04000L
#define O_DIRECTORY 040000L
#define O_NOFOLLOW 0100000L
#define O_LARGEFILE 0400000L
#define O_CLOEXEC 02000000L
#define MAP_PRIVATE 2L
#define MAP_ANON 0x20L
#define MAP_NORESERVE 0x4000L
static long prep(long p,size_t n,unsigned out){return n?(p?N(VM_SYS_PREFAULT,(uint64_t)p,n,out):-14):0;}
static long io(unsigned op,long fd,long buf,size_t len){
    if(fd<0)return -9;
    if(len>(size_t)LONG_MAX)return -22;
    if(len>4096)len=4096;
    long r=prep(buf,len,op==42);if(r<0)return r;
    if(op==42&&len){
        for(;;){
            r=N(VM_CONSOLE_READ,fd,buf,len);if(r==-25)break;
            if(r!=-11)return r;
            long fl=N(VM_SYS_POSIX_FCNTL,fd,VM_F_GETFL,0);
            if(fl<0||(fl&O_NONBLOCK))return -11;
            r=N(VM_SYS_NANOSLEEP,5000000,0,0);if(r<0)return r;
        }
    }
    r=N(op,(uint64_t)fd,(uint64_t)buf,len);
    /* Native ABI reports EPIPE. POSIX writers also receive SIGPIPE. */
    if(op==43&&r==-32){long pid=N(2,0,0,0),tid=N(VM_SYS_THREAD_GETTID,0,0,0);if(pid>0&&tid>0)N(VM_SYS_THREAD_SIGNAL,pid,tid,13);}
    return r;
}
/* WAIT/WAKE: private VA keys, or explicit shared-memfd frame keys.
 * REQUEUE_PRIVATE is required by musl's private condition-variable
 * broadcast handoff. No shared requeue, bitset, PI or robust-list yet. */
static long futex_native(long addr,long op,long value,long timeout,long target){
    if(addr&3)return -22;
    if(op!=128&&op!=129&&op!=0&&op!=1&&op!=131)return -38;
    if(op==131){ /* FUTEX_REQUEUE | FUTEX_PRIVATE_FLAG */
        if((target&3)||target==addr||value<0||value>INT_MAX||timeout<0||timeout>INT_MAX)return -22;
        long r=prep(addr,sizeof(uint32_t),0);if(r<0)return r;
        r=prep(target,sizeof(uint32_t),0);if(r<0)return r;
        uint64_t counts=((uint64_t)(uint32_t)timeout<<32)|(uint32_t)value;
        return N(VM_SYS_FUTEX_REQUEUE_PRIVATE,addr,target,counts);
    }
    long r=prep(addr,sizeof(uint32_t),0);if(r<0)return r;
    if(op==129||op==1){
        if(value<0||value>INT_MAX)return -22;
        return N(op==129?VM_SYS_FUTEX_WAKE:VM_SYS_FUTEX_WAKE_LOCAL,addr,value,0);
    }
    uint64_t ticks=VM_FUTEX_FOREVER;
    if(timeout){
        r=prep(timeout,sizeof(struct vm_musl_timespec),0);if(r<0)return r;
        const struct vm_musl_timespec *t=(const void *)(uintptr_t)timeout;
        if(t->sec<0||t->nsec<0||t->nsec>=1000000000|| (uint64_t)t->sec>(UINT64_MAX-101)/100)return -22;
        ticks=(uint64_t)t->sec*100+((uint64_t)t->nsec+VM_FUTEX_TICK_NS-1)/VM_FUTEX_TICK_NS;
        /* Round a nonzero relative timeout up by an extra tick so that
         * a call near a tick boundary does not time out prematurely. */
        if(ticks)ticks++;
    }
    return N(op==128?VM_SYS_FUTEX_WAIT:VM_SYS_FUTEX_WAIT_LOCAL,addr,(uint32_t)value,ticks);
}
static long sock_io(long fd,long buf,long count,long flags,unsigned direction){
    if(fd<0)return -9;
    if(count<0)return -22;
    unsigned allowed=VM_MSG_DONTWAIT|(direction==VM_SOCK_RECV?VM_MSG_PEEK:VM_MSG_NOSIGNAL);
    if((unsigned long)flags&~(unsigned long)allowed)return -95;
    if(count>VM_SOCKET_IO_MAX)count=VM_SOCKET_IO_MAX;
    long r=prep(buf,(size_t)count,direction==VM_SOCK_RECV);if(r<0)return r;
    struct vm_socket_io req={.address=PTR(buf),.length=(uint64_t)count,.direction=direction,.flags=(uint32_t)flags};
    r=N(VM_SYS_POSIX_SOCKIO,fd,PTR(&req),0);
    if(r==-32&&direction==VM_SOCK_SEND&&!(flags&VM_MSG_NOSIGNAL)){
        long pid=N(2,0,0,0),tid=N(VM_SYS_THREAD_GETTID,0,0,0);if(pid>0&&tid>0)N(VM_SYS_THREAD_SIGNAL,pid,tid,13);
    }
    return r;
}
/* AF_INET sockaddr bytes; network addresses are numeric host-order
 * inside the VibeMach ABI, never host Linux descriptor handles. */
static long inet_addr_in(long ptr,long length,struct vm_net_addr *a){
    if(length<16)return -22;long r=prep(ptr,16,0);if(r<0)return r;
    const uint8_t *b=(const void *)(uintptr_t)ptr;
    if(b[0]!=2||b[1])return -97;
    *a=(struct vm_net_addr){.port=(uint16_t)((unsigned)b[2]<<8|b[3]),.address=(uint32_t)b[4]<<24|(uint32_t)b[5]<<16|(uint32_t)b[6]<<8|b[7]};
    return 0;
}
static void inet_addr_out(long ptr,unsigned n,struct vm_net_addr a){
    uint8_t b[16]={2,0,(uint8_t)(a.port>>8),(uint8_t)a.port,(uint8_t)(a.address>>24),(uint8_t)(a.address>>16),(uint8_t)(a.address>>8),(uint8_t)a.address};
    if(n>16)n=16;for(unsigned j=0;j<n;j++)((uint8_t *)(uintptr_t)ptr)[j]=b[j];
}
static long inet_prepare_out(long ptr,long lenptr,unsigned *n){
    long r=prep(lenptr,4,1);if(r<0)return r;
    *n=*(uint32_t *)(uintptr_t)lenptr;if(*n>16)*n=16;
    return prep(ptr,*n,1);
}
static unsigned socket_flags(long type){return ((type&O_CLOEXEC)?VM_O_CLOEXEC:0)|((type&O_NONBLOCK)?VM_O_NONBLOCK:0);}
static long wait_fd(long fd,unsigned events){
    struct vm_pollfd item={(int32_t)fd,(int16_t)events,0};
    for(;;){
        long r=N(VM_SYS_POSIX_POLL,PTR(&item),1,0);if(r<0)return r;
        if(r)return item.revents&VM_POLLNVAL?-9:0;
        r=N(VM_SYS_NANOSLEEP,5000000,0,0);if(r<0)return r;
    }
}
static long inet_connect(long fd,long ptr,long length){
    struct vm_net_addr a;long r=inet_addr_in(ptr,length,&a);if(r<0)return r;
    r=N(VM_SYS_NETFD_CONNECT,fd,PTR(&a),0);
    if(r!=-115)return r;
    long fl=N(VM_SYS_POSIX_FCNTL,fd,VM_F_GETFL,0);if(fl<0)return fl;if(fl&O_NONBLOCK)return r;
    r=wait_fd(fd,VM_POLLOUT);if(r<0)return r;
    r=N(VM_SYS_POSIX_SOCKOPT,fd,VM_SOCK_ERROR,0);
    return r>0?-r:r;
}
static long inet_accept(long fd,long addr,long lenptr,long flags){
    if(flags&~(O_CLOEXEC|O_NONBLOCK))return -22;
    unsigned n=0;if(addr){long r=inet_prepare_out(addr,lenptr,&n);if(r<0)return r;}
    struct vm_net_addr peer={0};
    for(;;){
        long r=N(VM_SYS_NETFD_ACCEPT,fd,addr?PTR(&peer):0,socket_flags(flags));
        if(r>=0){if(addr){inet_addr_out(addr,n,peer);*(uint32_t*)(uintptr_t)lenptr=16;}return r;}
        if(r!=-11)return r;
        long fl=N(VM_SYS_POSIX_FCNTL,fd,VM_F_GETFL,0);if(fl<0)return fl;if(fl&O_NONBLOCK)return -11;
        r=wait_fd(fd,VM_POLLIN);if(r<0)return r;
    }
}
static long inet_name(long fd,long addr,long lenptr,unsigned peer){
    unsigned n;long r=inet_prepare_out(addr,lenptr,&n);if(r<0)return r;
    struct vm_net_addr a; r=N(VM_SYS_NETFD_NAME,fd,PTR(&a),peer);if(r<0)return r;
    inet_addr_out(addr,n,a);*(uint32_t*)(uintptr_t)lenptr=16;return 0;
}
/* Linux abstract sockaddr_un: family + exact length-delimited bytes. */
static long local_addr_in(long ptr,long length,struct vm_local_addr *a){
    if(length<4||length>2+VM_LOCAL_NAME_MAX)return -22;
    long r=prep(ptr,(size_t)length,0);if(r<0)return r;
    const uint8_t *b=(const void *)(uintptr_t)ptr;
    if(b[0]!=1||b[1])return -97;
    if(b[2])return -95;
    *a=(struct vm_local_addr){.length=(uint32_t)(length-2)};
    for(unsigned j=0;j<a->length;j++)a->name[j]=b[j+2];return 0;
}
static long local_prepare_out(long ptr,long lenptr,unsigned *n){
    long r=prep(lenptr,4,1);if(r<0)return r;
    *n=*(uint32_t *)(uintptr_t)lenptr;if(*n>VM_LOCAL_NAME_MAX+2)*n=VM_LOCAL_NAME_MAX+2;
    return prep(ptr,*n,1);
}
static void local_addr_out(long ptr,long lenptr,unsigned n,const struct vm_local_addr *a){
    unsigned length=a->length+2;if(n>length)n=length;
    uint8_t *b=(void *)(uintptr_t)ptr;
    if(n)b[0]=1;if(n>1)b[1]=0;
    for(unsigned j=2;j<n;j++)b[j]=a->name[j-2];
    *(uint32_t *)(uintptr_t)lenptr=length;
}
static long local_connect(long fd,long ptr,long length){
    struct vm_local_addr a;long r=local_addr_in(ptr,length,&a);if(r<0)return r;
    for(;;){
        r=N(VM_SYS_LOCAL_CONNECT,fd,PTR(&a),0);if(r!=-11)return r;
        long fl=N(VM_SYS_POSIX_FCNTL,fd,VM_F_GETFL,0);if(fl<0)return fl;if(fl&O_NONBLOCK)return r;
        r=N(VM_SYS_NANOSLEEP,5000000,0,0);if(r<0)return r;
    }
}
static long local_accept(long fd,long addr,long lenptr,long flags){
    if(flags&~(O_CLOEXEC|O_NONBLOCK))return -22;
    unsigned n=0;if(addr){long r=local_prepare_out(addr,lenptr,&n);if(r<0)return r;}
    struct vm_local_addr peer={0};
    for(;;){
        long r=N(VM_SYS_LOCAL_ACCEPT,fd,addr?PTR(&peer):0,socket_flags(flags));
        if(r>=0){if(addr)local_addr_out(addr,lenptr,n,&peer);return r;}
        if(r!=-11)return r;
        long fl=N(VM_SYS_POSIX_FCNTL,fd,VM_F_GETFL,0);if(fl<0)return fl;if(fl&O_NONBLOCK)return -11;
        r=wait_fd(fd,VM_POLLIN);if(r<0)return r;
    }
}
static long local_name(long fd,long addr,long lenptr,unsigned peer){
    unsigned n;long r=local_prepare_out(addr,lenptr,&n);if(r<0)return r;
    struct vm_local_addr a={0};r=N(VM_SYS_LOCAL_NAME,fd,PTR(&a),peer);if(r<0)return r;
    if(a.length>VM_LOCAL_NAME_MAX)return -5;
    local_addr_out(addr,lenptr,n,&a);return 0;
}
static long socket_listen(long fd,long backlog){
    long domain=N(VM_SYS_POSIX_SOCKOPT,fd,VM_SOCK_DOMAIN,0);
    if(domain<0)return domain;
    return domain==1?N(VM_SYS_LOCAL_LISTEN,fd,backlog<0?0:backlog,0):domain==2?N(VM_SYS_NETFD_LISTEN,fd,backlog,0):-97;
}
static long socket_accept(long fd,long addr,long lenptr,long flags){
    long domain=N(VM_SYS_POSIX_SOCKOPT,fd,VM_SOCK_DOMAIN,0);if(domain<0)return domain;
    return domain==1?local_accept(fd,addr,lenptr,flags):domain==2?inet_accept(fd,addr,lenptr,flags):-97;
}
static long socket_name(long fd,long addr,long lenptr,unsigned peer){
    long domain=N(VM_SYS_POSIX_SOCKOPT,fd,VM_SOCK_DOMAIN,0);if(domain<0)return domain;
    return domain==1?local_name(fd,addr,lenptr,peer):domain==2?inet_name(fd,addr,lenptr,peer):-97;
}
static long inet_io(long fd,long buf,long count,long flags,long addr,long arg,unsigned direction){
    if(fd<0)return -9;if(count<0)return -22;
    unsigned allowed=VM_MSG_DONTWAIT|(direction==VM_SOCK_RECV?VM_MSG_PEEK:VM_MSG_NOSIGNAL);
    if((unsigned long)flags&~(unsigned long)allowed)return -95;
    unsigned n=0;struct vm_net_io req={.address=PTR(buf),.direction=direction,.flags=(uint32_t)flags,.has_peer=!!addr};
    if(addr){
        long r=direction==VM_SOCK_SEND?inet_addr_in(addr,arg,&req.peer):inet_prepare_out(addr,arg,&n);
        if(r<0)return r;
    }
    if(count>VM_SOCKET_IO_MAX){if(direction==VM_SOCK_SEND)return -90;count=VM_SOCKET_IO_MAX;}
    req.length=(uint64_t)count;
    long r=prep(buf,(size_t)count,direction==VM_SOCK_RECV);if(r<0)return r;
    r=N(VM_SYS_NETFD_IO,fd,PTR(&req),0);
    if(r>=0&&direction==VM_SOCK_RECV&&addr){inet_addr_out(addr,n,req.peer);*(uint32_t*)(uintptr_t)arg=16;}
    if(r==-32&&direction==VM_SOCK_SEND&&!(flags&VM_MSG_NOSIGNAL)){long pid=N(2,0,0,0),tid=N(VM_SYS_THREAD_GETTID,0,0,0);if(pid>0&&tid>0)N(VM_SYS_THREAD_SIGNAL,pid,tid,13);}
    return r;
}
/* Used by musl's resolver only when no explicit resolv.conf is present. */
uint32_t __vibe_dns_server(void){long r=N(VM_SYS_NETFD_DNS,0,0,0);return r>0?(uint32_t)r:0;}
static long sock_msg(long fd,long message,long flags,unsigned direction){
    if(fd<0)return -9;
    unsigned allowed=VM_MSG_DONTWAIT|(direction==VM_SOCK_RECV?VM_MSG_PEEK|VM_MSG_CMSG_CLOEXEC:VM_MSG_NOSIGNAL);
    if((unsigned long)flags&~(unsigned long)allowed)return -95;
    long r=prep(message,sizeof(struct vm_musl_msghdr),direction==VM_SOCK_RECV);
    if(r<0)return r;
    struct vm_musl_msghdr *msg=(void *)(uintptr_t)message;
    if(msg->iovlen>1024||(!msg->name&&msg->namelen))return -95;
    unsigned addressed=!!msg->name,addrlen=msg->namelen>16?16:msg->namelen;
    long type=addressed?2:N(VM_SYS_POSIX_SOCKOPT,fd,VM_SOCK_TYPE,0);if(type<0)return type;
    unsigned datagram=type==2,network_msg=addressed||datagram;
    struct vm_net_io netreq={.direction=direction,.flags=(uint32_t)flags&~VM_MSG_CMSG_CLOEXEC,.has_peer=addressed};
    if(addressed){
        if(direction==VM_SOCK_SEND){r=inet_addr_in((long)msg->name,msg->namelen,&netreq.peer);if(r<0)return r;if(msg->controllen)return -95;}
        else{r=prep((long)msg->name,addrlen,1);if(r<0)return r;}
    }
    r=prep((long)msg->iov,msg->iovlen*sizeof(struct vm_musl_iovec),0);if(r<0)return r;
    const struct vm_musl_iovec *iov=(const void *)(uintptr_t)msg->iov;
    struct vm_socket_msg request={.direction=direction,.flags=(uint32_t)flags};
    unsigned char bytes[VM_UDP_MAX];
    request.address=PTR(bytes);
    size_t total=0;
    for(unsigned j=0;j<msg->iovlen;j++){
        if(iov[j].len>(size_t)LONG_MAX-total)return -22;total+=iov[j].len;
    }
    unsigned cap=network_msg?sizeof(bytes):VM_SOCKET_MSG_MAX;
    if(network_msg&&direction==VM_SOCK_SEND&&total>cap)return -90;
    unsigned n=(unsigned)(total>cap?cap:total);
    request.length=n;
    unsigned offset=0;
    for(unsigned j=0;j<msg->iovlen&&offset<n;j++){
        unsigned k=iov[j].len>n-offset?n-offset:(unsigned)iov[j].len;
        r=prep((long)(uintptr_t)iov[j].base,k,direction==VM_SOCK_RECV);if(r<0)return r;
        if(direction==VM_SOCK_SEND)for(unsigned a=0;a<k;a++)bytes[offset+a]=((const uint8_t *)iov[j].base)[a];
        offset+=k;
    }
    uint64_t control=msg->control,clen=msg->controllen;
    if(network_msg&&direction==VM_SOCK_SEND&&clen)return -95;
    if(direction==VM_SOCK_SEND&&clen){
        if(clen<sizeof(struct vm_musl_cmsg)||clen>sizeof(struct vm_musl_cmsg)+VM_SCM_FDS*4u)return -95;
        r=prep((long)control,(size_t)clen,0);if(r<0)return r;
        struct vm_musl_cmsg header;
        for(unsigned j=0;j<sizeof header;j++)((unsigned char*)&header)[j]=((const unsigned char*)(uintptr_t)control)[j];
        if(header.length<16||header.length>clen||header.level!=1||header.type!=1||(header.length-16)%4||clen>((header.length+7)&~7ULL))return -95;
        request.count=(unsigned)((header.length-16)/4);
        if(!request.count||request.count>VM_SCM_FDS)return -22;
        for(unsigned j=0;j<request.count*4;j++)((uint8_t*)request.descriptors)[j]=((const uint8_t*)(uintptr_t)control)[16+j];
    }
    if(!network_msg&&direction==VM_SOCK_RECV&&clen>=16){
        uint64_t cap=(clen-16)/4;if(cap>VM_SCM_FDS)cap=VM_SCM_FDS;
        request.count=(unsigned)cap;
        if(cap){uint64_t used=(16+cap*4+7)&~7ULL;if(used>clen)used=clen;r=prep((long)control,(size_t)used,1);if(r<0)return r;}
    }
    if(network_msg){
        netreq.address=PTR(bytes);netreq.length=n;r=N(VM_SYS_NETFD_IO,fd,PTR(&netreq),0);
        request.count=0;request.result_flags=netreq.result_flags;
    }else r=N(VM_SYS_POSIX_SOCKMSG,fd,PTR(&request),0);
    if(r<0){
        if(r==-32&&direction==VM_SOCK_SEND&&!(flags&VM_MSG_NOSIGNAL)){long pid=N(2,0,0,0),tid=N(VM_SYS_THREAD_GETTID,0,0,0);if(pid>0&&tid>0)N(VM_SYS_THREAD_SIGNAL,pid,tid,13);}
        return r;
    }
    if(direction==VM_SOCK_RECV){
        offset=0;
        for(unsigned j=0;j<msg->iovlen&&offset<(unsigned)r;j++){
            unsigned k=iov[j].len>(unsigned)r-offset?(unsigned)r-offset:(unsigned)iov[j].len;
            for(unsigned a=0;a<k;a++)((uint8_t*)iov[j].base)[a]=bytes[offset+a];
            offset+=k;
        }
        msg->flags=request.result_flags;msg->controllen=0;msg->namelen=0;
        if(addressed){inet_addr_out((long)msg->name,addrlen,netreq.peer);msg->namelen=16;}
        if(request.count){
            struct vm_musl_cmsg header={16+4u*request.count,1,1};
            unsigned used=(unsigned)((header.length+7)&~7ULL);if(used>clen)used=(unsigned)clen;
            for(unsigned j=0;j<used;j++)((uint8_t*)(uintptr_t)control)[j]=j<16?((const uint8_t*)&header)[j]:j<header.length?((const uint8_t*)request.descriptors)[j-16]:0;
            msg->controllen=used;
        }
    }
    return r;
}
static long sock_option(long fd,long level,long name,long ptr,long length){
    if(fd<0)return -9;
    if(level!=1)return -92; /* SOL_SOCKET only */
    if(name==17){ /* SO_PEERCRED: unlike other options, a 12-byte struct */
        long r=prep(length,sizeof(uint32_t),1);if(r<0)return r;
        uint32_t *len=(void *)(uintptr_t)length;unsigned n=*len;
        if(n>sizeof(struct vm_peercred))n=sizeof(struct vm_peercred);
        r=prep(ptr,n,1);if(r<0)return r;
        struct vm_peercred cred={0};r=N(VM_SYS_LOCAL_PEERCRED,fd,PTR(&cred),0);if(r<0)return r;
        for(unsigned j=0;j<n;j++)((unsigned char *)(uintptr_t)ptr)[j]=((unsigned char *)&cred)[j];
        *len=n;return 0;
    }
    unsigned opt;
    switch(name){
    case 3:opt=VM_SOCK_TYPE;break;
    case 4:opt=VM_SOCK_ERROR;break;
    case 7:opt=VM_SOCK_SNDBUF;break;
    case 8:opt=VM_SOCK_RCVBUF;break;
    case 38:opt=VM_SOCK_PROTOCOL;break;
    case 39:opt=VM_SOCK_DOMAIN;break;
    default:return -92;
    }
    long r=prep(length,sizeof(uint32_t),1);if(r<0)return r;
    uint32_t *len=(void *)(uintptr_t)length;
    unsigned n=*len;if(n>sizeof(int))n=sizeof(int);
    r=prep(ptr,n,1);if(r<0)return r;
    r=N(VM_SYS_POSIX_SOCKOPT,fd,opt,0);if(r<0)return r;
    int val=(int)r;
    for(unsigned j=0;j<n;j++)((unsigned char *)(uintptr_t)ptr)[j]=((unsigned char *)&val)[j];
    *len=n;
    return 0;
}
static long iov_io(unsigned op,long fd,long ptr,long count){
    if(count<0||count>1024)return -22;
    if(!count)return 0;
    long r=prep(ptr,(size_t)count*sizeof(struct vm_musl_iovec),0);if(r<0)return r;
    const struct vm_musl_iovec *v=(const void *)(uintptr_t)ptr;
    size_t total=0;
    for(long i=0;i<count;i++)if(v[i].len>(size_t)LONG_MAX-total)return -22;else total+=v[i].len;
    long done=0;
    for(long i=0;i<count;i++){
        if(!v[i].len)continue;
        r=io(op,fd,(long)(uintptr_t)v[i].base,v[i].len);
        if(r<0)return done?done:r;
        done+=r;if((size_t)r<v[i].len)break;
    }
    return done;
}
static int path_ready(long path){
    if(!path)return -14;
    for(unsigned i=0;i<64;i++){if((unsigned long)path>ULONG_MAX-i)return -14;long r=prep(path+i,1,0);if(r<0)return (int)r;if(!*(const char *)(uintptr_t)(path+i))return 0;}return -36;
}
static int path_ok(long dir,long path){
    int r=path_ready(path);if(r<0)return r;
    return dir==AT_CWD||*(const char *)(uintptr_t)path=='/'?0:-38;
}
static long openat_native(long dir,long path,long flags,long mode){
    int r=path_ok(dir,path);if(r<0)return r;
    const long allowed=3|O_CREAT|O_EXCL|O_NOCTTY|O_TRUNC|O_APPEND|O_DIRECTORY|O_NOFOLLOW|O_LARGEFILE|O_CLOEXEC|O_NONBLOCK;
    if(flags&~allowed||(flags&3)==3)return -95;
    unsigned f=(unsigned)(flags&3)+1;
    if(flags&O_CREAT)f|=VM_O_CREATE;
    if(flags&O_EXCL)f|=VM_O_EXCL;
    if(flags&O_TRUNC)f|=VM_O_TRUNC;
    if(flags&O_APPEND)f|=VM_O_APPEND;
    if(flags&O_DIRECTORY)f|=VM_O_DIRECTORY;
    if(flags&O_NOFOLLOW)f|=VM_O_NOFOLLOW;
    if(flags&O_CLOEXEC)f|=VM_O_CLOEXEC;
    if(flags&O_NONBLOCK)f|=VM_O_NONBLOCK;
    return N(VM_SYS_OPEN_COMPAT,(uint64_t)path,f,(flags&O_CREAT)?(uint64_t)mode:0);
}
static long stat_native(unsigned op,long arg,long dest){
    long r=prep(dest,sizeof(struct vm_musl_kstat),1);if(r<0)return r;
    struct vm_stat st={0};
    r=N(op,(uint64_t)arg,PTR(&st),0);if(r<0)return r;
    if(st.size>INT64_MAX||st.blocks>INT64_MAX)return -75;
    struct vm_musl_kstat k={.ino=st.inode,.mode=st.mode,.nlink=st.links,.uid=st.uid,.gid=st.gid,
       .size=(int64_t)st.size,.blksize=4096,.blocks=(int64_t)st.blocks,
       .at_sec=st.atime.seconds,.at_nsec=st.atime.nanoseconds,.mt_sec=st.mtime.seconds,
       .mt_nsec=st.mtime.nanoseconds,.ct_sec=st.ctime.seconds,.ct_nsec=st.ctime.nanoseconds};
    *(struct vm_musl_kstat *)(uintptr_t)dest=k;
    return 0;
}
static long fstatat_native(long dir,long path,long dest,long flags){
    if(flags&~(AT_SYMLINK_NOFOLLOW|AT_EMPTY_PATH|AT_NO_AUTOMOUNT))return -22;
    if(!path)return -14;long r=prep(path,1,0);if(r<0)return r;
    if((flags&AT_EMPTY_PATH)&&dir>=0&&!*(const char *)(uintptr_t)path)return stat_native(VM_SYS_FSTAT,dir,dest);
    r=path_ok(dir,path);if(r<0)return r;
    return stat_native(flags&AT_SYMLINK_NOFOLLOW?VM_SYS_LSTAT:VM_SYS_STAT,path,dest);
}
/* Pack one variable-length Linux dirent64 into the caller's buffer.
 * Require space for the largest native entry before advancing the cursor. */
static long dirent_native(long fd,long ptr,long size){
    if(size<88)return -22;
    long r=prep(ptr,88,1);if(r<0)return r;
    struct vm_dirent n={0};r=N(VM_SYS_READDIR_STAT,fd,PTR(&n),0);if(r<=0)return r;
    if(n.name_len>63||n.name[n.name_len])return -5;
    unsigned len=(19u+n.name_len+1u+7u)&~7u;
    unsigned char *p=(void *)(uintptr_t)ptr;
    for(unsigned i=0;i<len;i++)p[i]=0;
    for(unsigned i=0;i<8;i++){p[i]=(unsigned char)(n.inode>>(i*8));p[8+i]=(unsigned char)(n.next>>(i*8));}
    p[16]=(unsigned char)len;p[17]=(unsigned char)(len>>8);p[18]=n.type;
    for(unsigned i=0;i<n.name_len;i++)p[19+i]=(unsigned char)n.name[i];
    return len;
}
static long map_prot(long p){switch(p){case 0:return VM_PROT_NONE;case 1:return VM_PROT_READ;case 3:return VM_PROT_READ|VM_PROT_WRITE;default:return -95;}}
static long map_len(long n){if(n<=0||n>LONG_MAX-4095)return -22;return (n+4095)&~4095L;}
static long clock_native(long id,long out){
    unsigned clk;if(id==0)clk=VM_CLOCK_REALTIME;else if(id==1)clk=VM_CLOCK_MONOTONIC;else return -95;
    long r=prep(out,sizeof(struct vm_musl_timespec),1);if(r<0)return r;
    struct vm_time t={0};r=N(VM_SYS_CLOCK_GET,clk,PTR(&t),0);if(r<0)return r;
    if(t.seconds>INT64_MAX||t.nanoseconds>=1000000000ULL)return -75;
    *(struct vm_musl_timespec *)(uintptr_t)out=(struct vm_musl_timespec){(int64_t)t.seconds,(int64_t)t.nanoseconds};return 0;
}
static long sleep_native(long req,long rem){
    long r=prep(req,sizeof(struct vm_musl_timespec),0);if(r<0)return r;
    if(rem){r=prep(rem,sizeof(struct vm_musl_timespec),1);if(r<0)return r;}
    const struct vm_musl_timespec *t=(const void *)(uintptr_t)req;
    if(t->sec<0||t->sec>60||t->nsec<0||t->nsec>=1000000000LL)return -22;
    uint64_t ns=(uint64_t)t->sec*1000000000ULL+(uint64_t)t->nsec;
    r=N(VM_SYS_NANOSLEEP,ns,0,0);
    if(!r&&rem)*(struct vm_musl_timespec *)(uintptr_t)rem=(struct vm_musl_timespec){0,0};
    return r;
}
/* Linux generic AArch64 kernel termios wire ABI, not libc's larger struct.
 * Only the native PTY subset is implemented. Unsupported modes fail closed. */
struct vm_linux_termios {uint32_t iflag,oflag,cflag,lflag;uint8_t line,cc[19];};
_Static_assert(sizeof(struct vm_linux_termios)==36,"AArch64 kernel termios ABI");
static long tty_ioctl(long fd,long req,long ptr){
    long r;
    if(req==0x5413||req==0x5414){r=prep(ptr,sizeof(struct vm_winsize),req==0x5413);return r<0?r:N(req==0x5413?VM_SYS_TTY_GETSIZE:VM_SYS_TTY_SETSIZE,fd,ptr,0);}
    if(req==0x540f||req==0x5410||req==0x5429){r=prep(ptr,4,req!=0x5410);return r<0?r:N(VM_TTYGROUP,fd,req,ptr);}
    if(req<0x5401||req>0x5404)return -25;
    r=prep(ptr,sizeof(struct vm_linux_termios),req==0x5401);if(r<0)return r;
    r=N(VM_CONSOLE_ATTR,fd,req,ptr);if(r!=-25)return r;
    if(req>0x5402)return -25;
    struct vm_termios attr={0};struct vm_linux_termios *t=(void *)(uintptr_t)ptr;
    if(req==0x5401){
        r=N(VM_SYS_TTY_GETATTR,fd,PTR(&attr),0);if(r<0)return r;
        struct vm_linux_termios a={.iflag=(attr.flags&VM_TTY_ICRNL)?0x100:0,
          .oflag=(attr.flags&VM_TTY_ONLCR)?5:0,.cflag=0xbf,
          .lflag=((attr.flags&VM_TTY_ICANON)?2:0)|((attr.flags&VM_TTY_ECHO)?8:0)};
        a.cc[2]=attr.erase;a.cc[3]=attr.kill;a.cc[4]=attr.eof;a.cc[6]=1;*t=a;return 0;
    }
    if(t->line||t->iflag&~0x100u||(t->oflag!=0&&t->oflag!=5&&t->oflag!=1)||t->cflag!=0xbf||
       t->lflag&~10u||t->cc[5]||t->cc[6]!=1)return -95;
    for(unsigned i=0;i<19;i++)if(i!=2&&i!=3&&i!=4&&i!=6&&t->cc[i])return -95;
    attr.flags=((t->iflag&0x100)?VM_TTY_ICRNL:0)|((t->oflag&4)?VM_TTY_ONLCR:0)|
        ((t->lflag&2)?VM_TTY_ICANON:0)|((t->lflag&8)?VM_TTY_ECHO:0);
    attr.erase=t->cc[2];attr.kill=t->cc[3];attr.eof=t->cc[4];
    return N(VM_SYS_TTY_SETATTR,fd,PTR(&attr),0);
}
/* Copy pointer lists into the bounded native launch request. The kernel
 * copies the strings before switching the address space. */
static long exec_vector(long list,uint64_t out[VM_ARG_MAX],uint32_t *count){
    *count=0;if(!list)return 0;
    for(unsigned i=0;i<=VM_ARG_MAX;i++){
        unsigned long addr=(unsigned long)list;
        if(addr>ULONG_MAX-i*sizeof(uint64_t))return -14;addr+=i*sizeof(uint64_t);
        long r=prep((long)addr,sizeof(uint64_t),0);if(r<0)return r;
        /* Linux permits unaligned pointer arrays; copy without unaligned loads. */
        const unsigned char *p=(const void *)(uintptr_t)addr;uint64_t item=0;
        for(unsigned j=0;j<sizeof item;j++)item|=(uint64_t)p[j]<<(j*8);
        if(!item)return 0;if(i==VM_ARG_MAX)return -7;
        unsigned j=0;for(;j<VM_ARG_BYTES;j++){
            if(item>UINT64_MAX-j)return -14;r=prep((long)(item+j),1,0);if(r<0)return r;
            if(!*(const char *)(uintptr_t)(item+j))break;
        }
        if(j==VM_ARG_BYTES)return -7;
        out[i]=item;(*count)++;
    }
    return -7;
}
/* Public target SDK extension: avoids unsafe fork/vfork of pthreads. */
long vibe_spawn_explicit(const char *path,char *const argv[],char *const envp[],
                         const struct vibe_spawn_fd mappings[],size_t count,unsigned flags){
    if(count>VM_FD_MAX||flags&~VM_SPAWN_FLAGS)return -22;
    long r=path_ready((long)(uintptr_t)path);if(r<0)return r;
    struct vm_launch launch={0};
    r=exec_vector((long)(uintptr_t)argv,launch.argv,&launch.argc);if(r<0)return r;
    if(!launch.argc)return -22;
    r=exec_vector((long)(uintptr_t)envp,launch.envp,&launch.envc);if(r<0)return r;
    struct vm_spawn_fds req={.count=(uint32_t)count,.flags=flags};
    r=prep((long)(uintptr_t)mappings,count*sizeof(*mappings),0);if(r<0)return r;
    for(size_t j=0;j<count;j++)req.map[j]=mappings[j];
    return N(VM_SYS_SPAWN_EXPLICIT,PTR(path),PTR(&launch),PTR(&req));
}
static long exec_native(long path,long argv,long envp){
    long r=path_ready(path);if(r<0)return r;
    struct vm_launch launch={0};
    r=exec_vector(argv,launch.argv,&launch.argc);if(r<0)return r;
    if(!launch.argc)return -22;
    r=exec_vector(envp,launch.envp,&launch.envc);if(r<0)return r;
    return N(VM_SYS_POSIX_EXEC,path,PTR(&launch),0);
}
static long poll_native(long fds,long count,long timeout,long sigmask){
    if(count<0||count>VM_POLL_MAX)return -22;
    long r=prep(fds,(size_t)count*sizeof(struct vm_pollfd),1);if(r<0)return r;
    if(sigmask){
        r=prep(sigmask,8,0);if(r<0)return r;
        struct vx_poll req={*(const uint64_t *)(uintptr_t)sigmask,UINT64_MAX,0};
        if(timeout){
            r=prep(timeout,sizeof(struct vm_musl_timespec),0);if(r<0)return r;
            const struct vm_musl_timespec *ts=(const void *)(uintptr_t)timeout;
            if(ts->sec<0||ts->nsec<0||ts->nsec>=1000000000)return -22;
            req.sec=ts->sec;req.nsec=ts->nsec;
        }
        return N(VM_SIGPOLL,fds,count,PTR(&req));
    }
    uint64_t span=0,start=0;struct vm_time t={0};
    if(timeout){
        r=prep(timeout,sizeof(struct vm_musl_timespec),0);if(r<0)return r;
        const struct vm_musl_timespec *ts=(const void *)(uintptr_t)timeout;
        if(ts->sec<0||ts->nsec<0||ts->nsec>=1000000000||((uint64_t)ts->sec>(UINT64_MAX-(uint64_t)ts->nsec)/1000000000ULL))return -22;
        span=(uint64_t)ts->sec*1000000000ULL+(uint64_t)ts->nsec;
        r=N(VM_SYS_CLOCK_GET,VM_CLOCK_MONOTONIC,PTR(&t),0);if(r<0)return r;
        start=t.seconds*1000000000ULL+t.nanoseconds;
    }
    for(;;){
        r=N(VM_SYS_POSIX_POLL,fds,count,0);if(r|| (timeout&&!span))return r;
        uint64_t nap=10000000;
        if(timeout){
            r=N(VM_SYS_CLOCK_GET,VM_CLOCK_MONOTONIC,PTR(&t),0);if(r<0)return r;
            uint64_t elapsed=t.seconds*1000000000ULL+t.nanoseconds-start;
            if(elapsed>=span)return 0;if(nap>span-elapsed)nap=span-elapsed;
        }
        r=N(VM_SYS_NANOSLEEP,nap,0,0);if(r<0)return r;
    }
}
/* Linux fd_set uses unsigned long words. Never shift by >=64, which
 * would alias high descriptors to low descriptors or trigger UB. */
static long select_native(long n,long in,long out,long exc,long timeout,long pair){
    if(n<0||n>VM_FD_MAX)return -22;
    long mask=0,r;uint64_t input[3][(VM_FD_MAX+63)/64]={{0}},output[3][(VM_FD_MAX+63)/64]={{0}};
    long ptr[3]={in,out,exc};unsigned words=((unsigned)n+63)/64;
    if(pair){
        r=prep(pair,16,0);if(r<0)return r;
        const long *data=(const void *)(uintptr_t)pair;
        mask=data[0];if(mask&&data[1]!=8)return -22;
    }
    for(int k=0;k<3;k++)if(ptr[k]&&words){
        r=prep(ptr[k],words*8,1);if(r<0)return r;
        for(unsigned w=0;w<words;w++)input[k][w]=((uint64_t *)(uintptr_t)ptr[k])[w];
    }
    struct vm_pollfd list[VM_POLL_MAX];long used=0;
    for(int fd=0;fd<n;fd++){
        unsigned w=(unsigned)fd/64;uint64_t bit=UINT64_C(1)<<(fd%64);
        if(!((input[0][w]|input[1][w]|input[2][w])&bit))continue;
        list[used++]=(struct vm_pollfd){fd,((input[0][w]&bit)?VM_POLLIN:0)|((input[1][w]&bit)?VM_POLLOUT:0)|((input[2][w]&bit)?2:0),0};
    }
    r=poll_native(PTR(list),used,timeout,mask);if(r<0)return r;
    long ready=0;
    for(int j=0;j<used;j++){
        unsigned ev=list[j].revents,w=(unsigned)list[j].fd/64;uint64_t bit=UINT64_C(1)<<(list[j].fd%64);
        if(ev&VM_POLLNVAL)return -9;
        if((input[0][w]&bit)&&(ev&(VM_POLLIN|VM_POLLHUP|VM_POLLERR))){output[0][w]|=bit;ready++;}
        if((input[1][w]&bit)&&(ev&(VM_POLLOUT|VM_POLLERR))){output[1][w]|=bit;ready++;}
        if((input[2][w]&bit)&&(ev&2)){output[2][w]|=bit;ready++;}
    }
    for(int k=0;k<3;k++)if(ptr[k])for(unsigned w=0;w<words;w++)((uint64_t *)(uintptr_t)ptr[k])[w]=output[k][w];
    return ready;
}
/* Linux AArch64 numbers from musl 1.2.5 arch/aarch64/bits/syscall.h.in.
 * This is a deliberately bounded static POSIX profile, not Linux emulation. */
long __vibe_musl_syscall(long nr,long a,long b,long c,long d,long e,long f){
    long r,k;
    switch(nr){
    case 17: /* getcwd: native return includes trailing NUL */
        if(b<=0)return -22;r=prep(a,(size_t)b,1);return r<0?r:N(VM_SYS_GETCWD,a,b,0);
    case 23:return N(VM_SYS_POSIX_FCNTL,a,VM_F_DUPFD,0);
    case 24:if(a==b||c&~O_CLOEXEC)return -22;return N(VM_SYS_POSIX_DUP,a,b,!!(c&O_CLOEXEC));
    case 25:return N(VM_SYS_POSIX_FCNTL,a,b,c);
    case 29:return tty_ioctl(a,b,c);
    case 34: /* mkdirat: fixed 0755 mode */
        r=path_ok(a,b);if(r<0)return r;return c==0755||c==0777?N(53,b,0,0):-95;
    case 35: /* unlinkat */
        r=path_ok(a,b);if(r<0)return r;return c==0||c==AT_REMOVEDIR?N(c?55:54,b,0,0):-22;
    case 36: /* symlinkat */
        r=path_ok(b,c);if(r<0)return r;r=path_ready(a);return r<0?r:N(VM_SYS_SYMLINK,a,c,0);
    case 37: /* linkat, no special flags */
        if(e)return -95;r=path_ok(a,b);if(r<0)return r;r=path_ok(c,d);return r<0?r:N(VM_SYS_LINK,b,d,0);
    case 38: /* renameat: VibeMach refuses destination replacement */
        r=path_ok(a,b);if(r<0)return r;r=path_ok(c,d);return r<0?r:N(57,b,d,0);
    case 48:case 439:{
        if((nr==439&&(d&~0x200L))||(c&~7L))return -95;
        r=path_ok(a,b);if(r<0)return r;
        struct vm_stat st={0};r=N(VM_SYS_STAT,b,PTR(&st),0);if(r<0)return r;
        unsigned bits=st.mode>>(st.uid==1000?6:st.gid==1000?3:0);
        if((c&2)&&!(st.uid==0?(st.mode&0222):(bits&2)))return -13;
        if((c&4)&&!(st.uid==0?(st.mode&0444):(bits&4)))return -13;
        /* Native loader accepts regular executable images without Unix x bits. */
        if((c&1)&&((st.mode&0170000)!=0100000&&(st.mode&0170000)!=0040000))return -13;
        return 0;
    }
    case 46:if(b<0)return -22;return N(VM_SYS_POSIX_FTRUNCATE,a,b,0);
    case 49:r=path_ready(a);return r<0?r:N(VM_SYS_CHDIR,a,0,0);
    case 52:if(b&~0777L)return -95;return N(VM_SYS_CHMOD,a,b,1);
    case 53:r=path_ok(a,b);if(r<0)return r;if(c&~0777L)return -95;return N(VM_SYS_CHMOD,b,c,0);
    case 56:return openat_native(a,b,c,d);
    case 57:return N(41,a,0,0);
    case 59:
        if(b&~(O_CLOEXEC|O_NONBLOCK))return -95;r=prep(a,2*sizeof(int),1);
        return r<0?r:N(VM_SYS_POSIX_PIPE2,a,((b&O_CLOEXEC)?VM_O_CLOEXEC:0)|((b&O_NONBLOCK)?VM_O_NONBLOCK:0),0);
    case 61:return dirent_native(a,b,c);
    case 62:return N(44,a,b,c);
    case 63:return io(42,a,b,(size_t)c);
    case 64:return io(43,a,b,(size_t)c);
    case 65:return iov_io(42,a,b,c);
    case 66:return iov_io(43,a,b,c);
    case 19: /* eventfd2 */
        if(a<0||(uint64_t)a>UINT32_MAX||(b&~(O_CLOEXEC|O_NONBLOCK|1)))return -22;
        return N(VM_SYS_EVENTFD,a,socket_flags(b),b&1);
    case 85: /* timerfd_create: CLOCK_MONOTONIC */
        if(a!=1)return -95;
        if(b&~(O_CLOEXEC|O_NONBLOCK))return -22;
        return N(VM_SYS_TIMERFD,0,socket_flags(b),0);
    case 86:{ /* timerfd_settime: no realtime CANCEL_ON_SET */
        if(b&~1L)return -95;
        r=prep(c,sizeof(struct vm_timer_spec),0);if(r<0)return r;
        if(d){r=prep(d,sizeof(struct vm_timer_spec),1);if(r<0)return r;}
        const struct vm_timer_spec *v=(const void *)(uintptr_t)c;
        if(v->interval_sec>INT64_MAX||v->value_sec>INT64_MAX||v->interval_ns>=1000000000||v->value_ns>=1000000000)return -22;
        struct {uint64_t input,output,flags;} req={(uint64_t)c,(uint64_t)d,(uint64_t)b};
        return N(VM_SYS_TIMERFD_SET,a,PTR(&req),0);
    }
    case 87:
        r=prep(b,sizeof(struct vm_timer_spec),1);return r<0?r:N(VM_SYS_TIMERFD_GET,a,b,0);
    case 72:return select_native(a,b,c,d,e,f);
    case 73:if(d&&e!=8)return -22;return poll_native(a,b,c,d);
    case 78:r=path_ok(a,b);if(r<0)return r;if(d<0||d>4096)return -22;r=prep(c,(size_t)d,1);return r<0?r:N(VM_SYS_READLINK,b,c,d);
    case 79:return fstatat_native(a,b,c,d);
    case 80:return stat_native(VM_SYS_FSTAT,a,b);
    case 82:case 83:return N(VM_SYS_FDATASYNC,a,0,0);
    case 93:return N(VM_SYS_THREAD_EXIT,a,0,0);
    case 94:return N(VM_SYS_THREAD_EXIT_GROUP,a,0,0);
    case 96:return N(VM_SYS_THREAD_SETTID,a,0,0);
    case 172:return N(2,0,0,0);
    case 178:return N(VM_SYS_THREAD_GETTID,0,0,0);
    case 124:return N(VM_SYS_THREAD_YIELD,0,0,0);
    case 98:return futex_native(a,b,c,d,e);
    case 101:return sleep_native(a,b);
    case 113:return clock_native(a,b);
    case 115:if(b||!(a==0||a==1))return -95;return sleep_native(c,d);
    case 169: { /* gettimeofday; timezone struct not supported */
        if(b)return -95;if(!a)return 0;
        struct vm_musl_timespec t; r=clock_native(0,(long)(uintptr_t)&t);if(r<0)return r;
        r=prep(a,sizeof(t),1);if(r<0)return r;
        *(struct vm_musl_timespec *)(uintptr_t)a=(struct vm_musl_timespec){t.sec,t.nsec/1000};return 0;
    }
    case 102:case 103:{
        long in=nr==103?b:0,out=nr==103?c:b;
        if(in&&(r=prep(in,sizeof(struct vx_interval),0))<0)return r;
        if(out&&(r=prep(out,sizeof(struct vx_interval),1))<0)return r;
        return N(VM_ITIMER,a,in,out);}
    case 129:return N(VM_SYS_POSIX_KILL,(int)a,b,0);
    case 130:{long pid=N(2,0,0,0);return pid<0?pid:N(VM_SYS_THREAD_SIGNAL,pid,a,b);}
    case 131:return N(VM_SYS_THREAD_SIGNAL,a,b,c);
    case 132:
        if(a&&(r=prep(a,sizeof(struct vx_stack),0))<0)return r;
        if(b&&(r=prep(b,sizeof(struct vx_stack),1))<0)return r;
        return N(VM_SIGSTACK,a,b,0);
    case 133:case 136:
        if(b!=8)return -22;r=prep(a,8,nr==136);return r<0?r:N(nr==133?VM_SIGSUSPEND:VM_SIGPENDING,a,0,0);
    case 134:case 135:{
        size_t sz=nr==134?sizeof(struct vx_action):8;
        if(d!=8)return -22;
        if(b&&(r=prep(b,sz,0))<0)return r;
        if(c&&(r=prep(c,sz,1))<0)return r;
        return N(nr==134?VM_SIGACT:VM_SIGMASK,a,b,c);}
    case 137:
        if(d!=8)return -22;r=prep(a,8,0);if(r<0)return r;
        if(b&&(r=prep(b,sizeof(struct vx_info),1))<0)return r;
        if(c&&(r=prep(c,16,0))<0)return r;
        return N(VM_SIGWAIT,a,b,c);
    case 138:r=prep(c,sizeof(struct vx_info),0);return r<0?r:N(VM_SYS_POSIX_KILL,(int)a,b,c);
    case 154:case 155:case 156:case 157:return N(VM_GROUP,nr,a,b);
    case 174:case 175:case 176:case 177:return 1000; /* single user profile */
    case 166:return N(VM_SYS_UMASK,a&0777,0,0);
    case 173:return N(VM_SYS_POSIX_GETPPID,0,0,0);
    case 198:{ /* socket */
        if(a!=1&&a!=2)return -97;
        long type=b&~(O_CLOEXEC|O_NONBLOCK);
        if(a==1){if(type!=1)return -94;if(c)return -93;return N(VM_SYS_LOCAL_CREATE,socket_flags(b),0,0);}
        if(type!=1&&type!=2)return -94;
        if(c&&c!=(type==1?6:17))return -93;
        return N(VM_SYS_NETFD_CREATE,type,socket_flags(b),0);
    }
    case 199: /* socketpair(AF_UNIX, SOCK_STREAM | flags, 0) */
        if(a!=1)return -97;
        if((b&~(O_CLOEXEC|O_NONBLOCK))!=1)return -94;
        if(c)return -93;
        r=prep(d,2*sizeof(int),1);
        return r<0?r:N(VM_SYS_POSIX_SOCKETPAIR,d,((b&O_CLOEXEC)?VM_O_CLOEXEC:0)|((b&O_NONBLOCK)?VM_O_NONBLOCK:0),0);
    case 200:{
        long domain=N(VM_SYS_POSIX_SOCKOPT,a,VM_SOCK_DOMAIN,0);if(domain<0)return domain;
        if(domain==1){struct vm_local_addr address;r=local_addr_in(b,c,&address);return r<0?r:N(VM_SYS_LOCAL_BIND,a,PTR(&address),0);}
        if(domain!=2)return -97;
        struct vm_net_addr address;r=inet_addr_in(b,c,&address);return r<0?r:N(VM_SYS_NETFD_BIND,a,PTR(&address),0);
    }
    case 201:return socket_listen(a,b);
    case 202:return socket_accept(a,b,c,0);
    case 203:{
        long domain=N(VM_SYS_POSIX_SOCKOPT,a,VM_SOCK_DOMAIN,0);if(domain<0)return domain;
        return domain==1?local_connect(a,b,c):domain==2?inet_connect(a,b,c):-97;
    }
    case 204:return socket_name(a,b,c,0);
    case 205:return socket_name(a,b,c,1);
    case 206:return e?inet_io(a,b,c,d,e,f,VM_SOCK_SEND):sock_io(a,b,c,d,VM_SOCK_SEND);
    case 207:return e?inet_io(a,b,c,d,e,f,VM_SOCK_RECV):sock_io(a,b,c,d,VM_SOCK_RECV);
    case 208:
        if(b!=6||c!=1||e!=4)return -92;
        r=prep(d,4,0);return r<0?r:N(VM_SYS_NETFD_SETOPT,a,c,*(int*)(uintptr_t)d);
    case 242:return socket_accept(a,b,c,d);
    case 209:return sock_option(a,b,c,d,e);
    case 210:return N(VM_SYS_POSIX_SHUTDOWN,a,b,0);
    case 211:return sock_msg(a,b,c,VM_SOCK_SEND);
    case 212:return sock_msg(a,b,c,VM_SOCK_RECV);
    case 220: /* clone(SIGCHLD, NULL, NULL, NULL, NULL) only */
        if(a!=17||b||c||d||e)return -38;return N(VM_SYS_POSIX_FORK,0,0,0);
    case 221:return exec_native(a,b,c);
    case 260: /* wait4 without rusage, WNOHANG or blocking */
        if(d||c&~11L)return -95;if(b){r=prep(b,sizeof(int),1);if(r<0)return r;}return N(VM_SYS_POSIX_WAIT,(int)a,b,c);
    case 214:return 0; /* no brk arena; musl mallocng uses anonymous mmap */
    case 215:k=map_len(b);return k<0?k:N(VM_SYS_UNMAP,a,k,0);
    case 222: /* mmap: anonymous, shared memfd, private file snapshot, no MAP_FIXED */
        if((d==1||(d&~MAP_NORESERVE)==MAP_PRIVATE)&&e>=0&&f>=0){
            k=map_len(b);if(k<0)return k;r=map_prot(c);if(r<0)return r;
            struct vm_mem_map request={(uint64_t)k,(uint64_t)f,(uint64_t)r};
            return N(d==1?VM_SYS_MEMFD_MAP:VM_SYS_FILE_MAP_PRIVATE,e,PTR(&request),0);
        }
        if(e!=-1||f||((d&~MAP_NORESERVE)!=(MAP_PRIVATE|MAP_ANON)))return -95;
        k=map_len(b);if(k<0)return k;r=map_prot(c);return r<0?r:N(VM_SYS_MAP_ANY,k,r,0);
    case 226:if(!b)return 0;k=map_len(b);if(k<0)return k;r=map_prot(c);return r<0?r:N(VM_SYS_PROTECT,a,k,r);
    case 279: /* memfd_create, name is diagnostic only */
        if(b&~1L)return -95;
        r=path_ready(a);return r<0?r:N(VM_SYS_MEMFD_CREATE,b,0,0);
    case 278: /* RNG: short results are legal; no fabricated entropy */
        if(c&~1L||b<0)return -22;if(!b)return 0;if(b>64)b=64;
        r=prep(a,(size_t)b,1);return r<0?r:N(VM_SYS_GETRANDOM,a,b,0);
    default:return -38;
    }
}


#ifndef VM_MUSL_HOST_TEST
/* Musl's assembly clone path is replaced at build time. Do NOT invoke
 * Linux clone using a raw SVC; the kernel starts EL0 directly at entry. */
static __attribute__((noreturn)) void vm_thread_return(int status){
    N(VM_SYS_THREAD_EXIT,status,0,0);__builtin_trap();
}
__attribute__((visibility("hidden"))) int __clone(int (*fn)(void*),void *stack,int flags,void *arg,int *ptid,void *tls,int *ctid){
    struct vm_thread_launch request={.entry=PTR(fn),.stack=PTR(stack)&~UINT64_C(15),.flags=(uint32_t)flags,.arg=PTR(arg),
       .ptid=PTR(ptid),.tls=PTR(tls),.ctid=PTR(ctid),.return_pc=PTR(vm_thread_return)};
    return (int)N(VM_SYS_THREAD_CLONE,PTR(&request),0,0);
}
__attribute__((noreturn,visibility("hidden"))) void __unmapself(void *base,size_t len){
    N(VM_SYS_THREAD_EXIT,0,PTR(base),len);
    /* If the mapping could not be unmapped, leave it until process exit.
       Never return to musl's detached-thread stack. */
    N(VM_SYS_THREAD_EXIT,0,0,0);__builtin_trap();
}
#endif
