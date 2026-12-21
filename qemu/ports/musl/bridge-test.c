/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bridge.h"
#include "abi/file_calls.h"
#include "abi/process_calls.h"
#include "abi/vm_calls.h"
#include "abi/vm_time.h"
#include "abi/posix_calls.h"
#include "abi/socket_calls.h"
#include "abi/futex_calls.h"
#include "abi/thread_calls.h"
#include "abi/event_calls.h"
#include "abi/local_calls.h"
#include "abi/spawn_calls.h"
extern long vibe_spawn_explicit(const char *,char *const[],char *const[],const struct vibe_spawn_fd [],size_t,unsigned);
#include "abi/unix_calls.h"
#define P(p) ((long)(uintptr_t)(p))
#define S(n,a,b,c,d,e,f) __vibe_musl_syscall(n,a,b,c,d,e,f)
static unsigned last,calls;
static uint64_t aa,bb,cc;
static int deny,broken,signals;
static struct vm_socket_io last_io;
long vm_musl_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){
    if(n==VM_SYS_PREFAULT)return deny?-14:0;
    calls++;last=n;aa=a;bb=b;cc=c;
    switch(n){
    case VM_CONSOLE_READ:case VM_CONSOLE_ATTR:return -25;
    case VM_SYS_OPEN_COMPAT:return 3;
    case VM_SYS_LOCAL_PEERCRED:*(struct vm_peercred *)(uintptr_t)b=(struct vm_peercred){9,1000,1000};return 0;
    case VM_SYS_CHMOD:assert(b<=0777&&c<=1);return 0;
    case VM_SYS_UMASK:assert(a<=0777);return 022;
    case VM_SYS_TTY_GETATTR:*(struct vm_termios *)(uintptr_t)b=(struct vm_termios){VM_TTY_ICANON|VM_TTY_ECHO|VM_TTY_ICRNL|VM_TTY_ONLCR,127,21,4,0};return 0;
    case VM_SYS_TTY_SETATTR:{const struct vm_termios *t=(const void *)(uintptr_t)b;assert(t->flags==0&&t->erase==127&&t->kill==21&&t->eof==4);return 0;}
    case VM_SYS_MAP_ANY:return 0x80040000;
    case VM_SYS_READDIR_STAT:{struct vm_dirent *d=(void*)(uintptr_t)b;*d=(struct vm_dirent){.inode=12,.next=8,.name_len=4,.type=8,.name="test"};return 1;}
    case VM_SYS_FSTAT:case VM_SYS_STAT:case VM_SYS_LSTAT:{struct vm_stat *st=(void*)(uintptr_t)b;*st=(struct vm_stat){.inode=12,.size=12345,.blocks=8,.mode=0100644,.links=1,.uid=1000,.gid=100,.mtime={42,123,0}};return 0;}
    case VM_SYS_CLOCK_GET:{struct vm_time *t=(void*)(uintptr_t)b;*t=(struct vm_time){7,456};return 0;}
    case 42: memset((void*)(uintptr_t)b,'X',(size_t)c);return (long)c;
    case 43:return (long)c;
    case VM_SYS_POSIX_SOCKETPAIR:{int *fd=(void *)(uintptr_t)a;fd[0]=4;fd[1]=5;return 0;}
    case VM_SYS_POSIX_SOCKIO:{
        last_io=*(const struct vm_socket_io *)(uintptr_t)b;
        if(last_io.direction==VM_SOCK_RECV)memset((void *)(uintptr_t)last_io.address,'S',(size_t)last_io.length);
        return broken?-32:(long)last_io.length;}
    case VM_SYS_POSIX_SOCKMSG:{
        struct vm_socket_msg *m=(void *)(uintptr_t)b;
        if(m->direction==VM_SOCK_SEND){assert(m->count==2&&m->descriptors[0]==4&&m->descriptors[1]==5&&m->length==5&&!memcmp((void*)(uintptr_t)m->address,"hello",5));return 5;}
        assert(m->count>=1&&(m->flags&VM_MSG_CMSG_CLOEXEC));
        memcpy((void*)(uintptr_t)m->address,"pong",4);m->count=1;m->descriptors[0]=6;m->result_flags=VM_MSG_CTRUNC;return 4;}
    case VM_SYS_MEMFD_CREATE:return 8;
    case VM_SYS_FILE_MAP_PRIVATE:case VM_SYS_MEMFD_MAP:{const struct vm_mem_map *m=(void *)(uintptr_t)b;assert(m->length==8192&&m->offset==4096&&m->protection==(VM_PROT_READ|VM_PROT_WRITE));return 0x82000000;}
    case VM_SYS_POSIX_SOCKOPT:return b==VM_SOCK_TYPE?(a==9?2:1):b==VM_SOCK_DOMAIN?(a==9?2:1):b==VM_SOCK_SNDBUF?8192:0;
    case VM_SYS_EVENTFD:assert(a==7&&c==1);return 96;
    case VM_SYS_TIMERFD:return 97;
    case VM_SYS_TIMERFD_SET:{const uint64_t *q=(void*)(uintptr_t)b;const struct vm_timer_spec *v=(void*)(uintptr_t)q[0];assert(v->value_ns==50&&q[2]==1);return 0;}
    case VM_SYS_TIMERFD_GET:*(struct vm_timer_spec*)(uintptr_t)b=(struct vm_timer_spec){0,0,0,50};return 0;
    case VM_SYS_LOCAL_CREATE:return 10;
    case VM_SYS_LOCAL_BIND:case VM_SYS_LOCAL_CONNECT:{const struct vm_local_addr *q=(void*)(uintptr_t)b;assert(q->length==4&&q->name[0]==0&&q->name[1]=='v'&&q->name[2]==0&&q->name[3]=='m');return 0;}
    case VM_SYS_LOCAL_LISTEN:return 0;
    case VM_SYS_LOCAL_NAME:case VM_SYS_LOCAL_ACCEPT:if(b)*(struct vm_local_addr*)(uintptr_t)b=(struct vm_local_addr){.length=4,.name={0,'v',0,'m'}};return n==VM_SYS_LOCAL_ACCEPT?11:0;
    case VM_SYS_NETFD_CREATE:assert(a==1||a==2);return 9;
    case VM_SYS_NETFD_CONNECT:{const struct vm_net_addr *p=(void*)(uintptr_t)b;assert(p->address==0x0a000202&&p->port==40808);return -115;}
    case VM_SYS_POSIX_FCNTL:return a==9?04000:0;
    case VM_SYS_NETFD_NAME:*(struct vm_net_addr*)(uintptr_t)b=(struct vm_net_addr){0x0a000202,40808,0};return 0;
    case VM_SYS_NETFD_IO:{struct vm_net_io *p=(void*)(uintptr_t)b;assert(a==9&&p->length==4);
        if(p->direction==VM_SOCK_SEND){assert(p->has_peer&&p->peer.address==0x0a000202&&p->peer.port==40808&&!memcmp((void*)(uintptr_t)p->address,"echo",4));}
        else {p->peer=(struct vm_net_addr){0x0a000202,40808,0};memcpy((void*)(uintptr_t)p->address,"echo",4);}return 4;}
    case VM_SYS_NETFD_DNS:return 0x0a000203;
    case VM_SYS_THREAD_GETTID:case VM_SYS_THREAD_SETTID:return 65537;
    case VM_SYS_THREAD_SIGNAL:assert(a==4&&b==65537&&(c==10||c==13));if(c==13)signals++;return 0;
    case VM_SYS_THREAD_YIELD:case VM_SYS_THREAD_EXIT:case VM_SYS_THREAD_EXIT_GROUP:return 0;
    case VM_SYS_POSIX_KILL:assert(a==4&&b==13);signals++;return 0;
    case VM_SYS_FUTEX_WAIT:case VM_SYS_FUTEX_WAIT_LOCAL:return -11;
    case VM_SYS_FUTEX_WAKE:case VM_SYS_FUTEX_WAKE_LOCAL:return 0;
    case VM_SYS_FUTEX_REQUEUE_PRIVATE:return 1;
    case VM_SYS_SPAWN_EXPLICIT:{const struct vm_launch *l=(void*)(uintptr_t)b;const struct vm_spawn_fds *q=(void*)(uintptr_t)c;
        assert(!strcmp((void*)(uintptr_t)a,"/bin/child")&&l->argc==2&&l->envc==1);
        assert(!strcmp((void*)(uintptr_t)l->argv[1],"arg")&&!strcmp((void*)(uintptr_t)l->envp[0],"X=Y"));
        assert(q->count==2&&q->flags==VM_SPAWN_NEW_GROUP&&q->map[0].source==9&&q->map[0].destination==7&&q->map[1].destination==1);
        return 25;}
    case VM_SYS_POSIX_FORK:return 25;
    case VM_SYS_POSIX_EXEC:{const struct vm_launch *l=(void*)(uintptr_t)b;assert(l->argc==2&&l->envc==1&&!strcmp((void*)(uintptr_t)l->argv[1],"arg")&&!strcmp((void*)(uintptr_t)l->envp[0],"X=Y"));return -2;}
    case VM_SYS_POSIX_WAIT:if(b)*(int*)(uintptr_t)b=7<<8;return 25;
    case VM_SYS_POSIX_POLL:{struct vm_pollfd *p=(void*)(uintptr_t)a;if(b){p[0].revents=VM_POLLIN;return 1;}return 0;}
    case 2:return 4;
    default:return 0;
    }
}
int main(void){
    char *av[]={"/bin/child","arg",0},*ev[]={"X=Y",0};
    struct vibe_spawn_fd mp[]={{9,7},{8,1}};
    assert(vibe_spawn_explicit(av[0],av,ev,mp,2,VM_SPAWN_NEW_GROUP)==25&&last==VM_SYS_SPAWN_EXPLICIT);
    assert(vibe_spawn_explicit(av[0],av,ev,mp,129,0)==-22);
    assert(vibe_spawn_explicit(av[0],av,ev,mp,2,4)==-22);
    unsigned n=calls;assert(S(220,0,0,0,0,0,0)==-38&&calls==n);
    struct vm_peercred cred={0};uint32_t clen=sizeof(cred);
    assert(S(209,3,1,17,P(&cred),P(&clen),0)==0&&cred.pid==9&&cred.uid==1000&&cred.gid==1000&&clen==sizeof(cred));
    assert(S(52,3,0600,0,0,0,0)==0&&last==VM_SYS_CHMOD&&aa==3&&bb==0600&&cc==1);
    assert(S(53,-100,P("/disk/test"),0400,0,0,0)==0&&last==VM_SYS_CHMOD&&bb==0400&&cc==0);
    assert(S(166,077,0,0,0,0,0)==022&&last==VM_SYS_UMASK&&aa==077);
    assert(S(56,-100,P("/disk/test"),1|0100|0200,0666,0,0)==3);
    assert(last==VM_SYS_OPEN_COMPAT&&bb==(VM_O_WRITE|VM_O_CREATE|VM_O_EXCL)&&cc==0666);
    assert(S(56,-100,P("x"),04000|02000000,0,0,0)==3&&bb==(VM_O_READ|VM_O_NONBLOCK|VM_O_CLOEXEC));
    n=calls;assert(S(56,-100,P("x"),010000,0,0,0)==-95&&calls==n);
    assert(S(56,7,P("relative"),0,0,0,0)==-38&&calls==n);
    char buf[5000];assert(S(63,3,P(buf),sizeof buf,0,0,0)==4096&&buf[4095]=='X');
    struct vm_musl_iovec v[2]={{buf,10},{buf+10,5}};
    assert(S(66,1,P(v),2,0,0,0)==15&&last==43);
    assert(S(66,1,P(v),-1,0,0,0)==-22);
    deny=1;n=calls;assert(S(63,3,P(buf),5,0,0,0)==-14&&calls==n);deny=0;
    struct vm_musl_kstat st;assert(S(80,3,P(&st),0,0,0,0)==0&&st.size==12345&&st.uid==1000&&st.mt_nsec==123);
    assert(S(79,-100,P("/disk/test"),P(&st),0x100,0,0)==0&&last==VM_SYS_LSTAT);
    assert(S(79,3,P(""),P(&st),0x1000,0,0)==0&&last==VM_SYS_FSTAT);
    assert(S(222,0,4097,0,0x22,-1,0)==0x80040000&&aa==8192&&bb==VM_PROT_NONE);
    assert(S(226,0x80041000,4096,3,0,0,0)==0&&last==VM_SYS_PROTECT&&cc==(VM_PROT_READ|VM_PROT_WRITE));
    assert(S(222,0,4096,5,0x22,-1,0)==-95);
    assert(S(222,0,4096,3,0x32,-1,0)==-95);
    unsigned char dir[128];memset(dir,0x55,sizeof dir);n=calls;
    assert(S(61,3,P(dir),16,0,0,0)==-22&&calls==n);
    assert(S(61,3,P(dir),sizeof dir,0,0,0)==24&&dir[16]==24&&dir[18]==8&&!strcmp((char*)dir+19,"test")&&dir[24]==0x55);
    struct vm_musl_timespec t;assert(S(113,1,P(&t),0,0,0,0)==0&&t.sec==7&&t.nsec==456&&aa==VM_CLOCK_MONOTONIC);
    assert(S(101,P(&t),0,0,0,0,0)==0&&aa==7000000456ULL);
    assert(S(169,P(&t),0,0,0,0,0)==0&&t.sec==7&&t.nsec==0&&aa==VM_CLOCK_REALTIME);
    assert(S(169,P(&t),1,0,0,0,0)==-95);
    assert(S(172,0,0,0,0,0,0)==4);
    struct {uint32_t i,o,c,l;uint8_t line,cc[19];} tty={0};
    assert(sizeof tty==36&&S(29,3,0x5401,P(&tty),0,0,0)==0&&tty.i==0x100&&tty.o==5&&tty.l==10&&tty.cc[6]==1);
    tty.i=tty.o=tty.l=0;assert(S(29,3,0x5402,P(&tty),0,0,0)==0&&last==VM_SYS_TTY_SETATTR);
    tty.l=1;n=calls;assert(S(29,3,0x5402,P(&tty),0,0,0)==-95&&calls==n+1);
    assert(S(29,3,0x5403,P(&tty),0,0,0)==-25);
    assert(S(220,17,0,0,0,0,0)==25&&last==VM_SYS_POSIX_FORK);
    n=calls;assert(S(220,0x4111,0,0,0,0,0)==-38&&calls==n);
    char *args[]={"hello","arg",0},*env[]={"X=Y",0};
    assert(S(221,P("/bin/hello"),P(args),P(env),0,0,0)==-2&&last==VM_SYS_POSIX_EXEC);
    int status=0;assert(S(260,25,P(&status),0,0,0,0)==25&&status==(7<<8));
    assert(S(24,5,7,02000000,0,0,0)==0&&last==VM_SYS_POSIX_DUP&&cc==1);
    assert(S(24,5,5,0,0,0,0)==-22);
    assert(S(59,P(buf),04000|02000000,0,0,0,0)==0&&last==VM_SYS_POSIX_PIPE2&&bb==(VM_O_CLOEXEC|VM_O_NONBLOCK));
    struct vm_pollfd poll={3,VM_POLLIN,0};struct vm_musl_timespec zero={0,0};
    assert(S(73,P(&poll),1,P(&zero),0,0,0)==1&&poll.revents==VM_POLLIN);
    assert(S(73,P(&poll),1,P(&zero),1,0,0)==-22);
    uint64_t mask=0,rd=8;
    assert(S(73,P(&poll),1,P(&zero),P(&mask),8,0)==0&&last==VM_SIGPOLL);
    assert(S(72,4,P(&rd),0,0,P(&zero),0)==1&&rd==8);
    int sp[2]={-1,-1};
    assert(S(199,1,1|04000|02000000,0,P(sp),0,0)==0&&sp[0]==4&&sp[1]==5);
    assert(last==VM_SYS_POSIX_SOCKETPAIR&&bb==(VM_O_NONBLOCK|VM_O_CLOEXEC));
    n=calls;assert(S(199,2,1,0,P(sp),0,0)==-97&&calls==n);
    assert(S(199,1,2,0,P(sp),0,0)==-94&&calls==n);
    assert(S(199,1,1,6,P(sp),0,0)==-93&&calls==n);
    deny=1;assert(S(199,1,1,0,P(sp),0,0)==-14&&calls==n);deny=0;
    assert(S(206,4,P(buf),10,VM_MSG_NOSIGNAL,0,0)==10&&last_io.direction==VM_SOCK_SEND&&last_io.flags==VM_MSG_NOSIGNAL);
    assert(S(207,5,P(buf),sizeof buf,VM_MSG_PEEK|VM_MSG_DONTWAIT,0,0)==4096&&buf[4095]=='S'&&last_io.direction==VM_SOCK_RECV);
    n=calls;assert(S(206,4,P(buf),10,VM_MSG_PEEK,0,0)==-95&&calls==n);
    assert(S(207,4,P(buf),10,0,1,0)==-14&&calls==n);
    broken=1;assert(S(206,4,P(buf),10,VM_MSG_NOSIGNAL,0,0)==-32&&!signals);
    assert(S(206,4,P(buf),10,0,0,0)==-32&&signals==1);broken=0;
    assert(S(210,4,1,0,0,0,0)==0&&last==VM_SYS_POSIX_SHUTDOWN&&aa==4&&bb==1);
    int val=0;uint32_t len=sizeof(val);
    assert(S(209,4,1,3,P(&val),P(&len),0)==0&&val==1&&len==sizeof(val));
    len=1;buf[1]='!';assert(S(209,4,1,7,P(buf),P(&len),0)==0&&len==1&&buf[1]=='!');
    n=calls;assert(S(209,4,6,3,P(&val),P(&len),0)==-92&&calls==n);
    uint32_t word=3;struct vm_musl_timespec ft={0,15000001};
    assert(S(98,P(&word),128,3,P(&ft),0,0)==-11&&last==VM_SYS_FUTEX_WAIT&&bb==3&&cc==3);
    assert(S(98,P(&word),128,3,0,0,0)==-11&&cc==VM_FUTEX_FOREVER);
    ft.sec=61;ft.nsec=0;assert(S(98,P(&word),128,3,P(&ft),0,0)==-11&&cc==6101);
    ft.sec=-1;n=calls;assert(S(98,P(&word),128,3,P(&ft),0,0)==-22&&calls==n);
    assert(S(98,P(&word),0,3,0,0,0)==-11&&last==VM_SYS_FUTEX_WAIT_LOCAL);
    assert(S(98,P(&word),129,INT32_MAX,0,0,0)==0&&last==VM_SYS_FUTEX_WAKE&&bb==INT32_MAX);
    uint32_t destination=5;
    assert(S(98,P(&word),131,0,1,P(&destination),0)==1&&last==VM_SYS_FUTEX_REQUEUE_PRIVATE&&aa==(uint64_t)P(&word)&&bb==(uint64_t)P(&destination)&&cc==(UINT64_C(1)<<32));
    assert(S(98,P(&word),131,2,3,P(&destination),0)==1&&cc==((UINT64_C(3)<<32)|2));
    assert(S(98,P(&word),131,0,-1,P(&destination),0)==-22);
    assert(S(98,P(&word),131,0,1,P(&word),0)==-22);
    assert(S(98,P(&word),3,0,1,P(&destination),0)==-38); /* shared requeue unsupported */

    struct vm_musl_iovec iov[2]={{(void*)"he",2},{(void*)"llo",3}};
    struct {struct vm_musl_cmsg h;int32_t fds[2];} ctrl={{24,1,1},{4,5}};
    struct vm_musl_msghdr msg={.iov=P(iov),.iovlen=2,.control=P(&ctrl),.controllen=sizeof(ctrl)};
    assert(S(211,3,P(&msg),0,0,0,0)==5&&last==VM_SYS_POSIX_SOCKMSG);
    ctrl.h.type=2;n=calls;assert(S(211,3,P(&msg),0,0,0,0)==-95&&calls==n+1);
    char out1[2],out2[3];iov[0]=(struct vm_musl_iovec){out1,2};iov[1]=(struct vm_musl_iovec){out2,3};
    assert(S(212,3,P(&msg),VM_MSG_CMSG_CLOEXEC,0,0,0)==4&&!memcmp(out1,"po",2)&&!memcmp(out2,"ng",2));
    assert(ctrl.h.length==20&&ctrl.h.level==1&&ctrl.h.type==1&&ctrl.fds[0]==6&&msg.controllen==24&&msg.flags==VM_MSG_CTRUNC);
    assert(S(279,P("bitmap"),1,0,0,0,0)==8&&last==VM_SYS_MEMFD_CREATE&&aa==1);
    assert(S(46,8,8192,0,0,0,0)==0&&last==VM_SYS_POSIX_FTRUNCATE);
    assert(S(222,0,8192,3,1,8,4096)==0x82000000&&last==VM_SYS_MEMFD_MAP&&aa==8);
    unsigned char sa[16]={2,0,0x9f,0x68,10,0,2,2},peer[16]={0};
    uint32_t salen=16;
    assert(S(198,2,1|04000|02000000,6,0,0,0)==9&&last==VM_SYS_NETFD_CREATE&&bb==(VM_O_NONBLOCK|VM_O_CLOEXEC));
    assert(S(203,9,P(sa),16,0,0,0)==-115);
    assert(S(205,9,P(peer),P(&salen),0,0,0)==0&&salen==16&&!memcmp(sa,peer,16));
    assert(S(198,2,2,17,0,0,0)==9);
    assert(S(206,9,P("echo"),4,0,P(sa),16)==4&&last==VM_SYS_NETFD_IO);
    memset(peer,0,16);assert(S(207,9,P(buf),4,0,P(peer),P(&salen))==4&&!memcmp(buf,"echo",4)&&!memcmp(peer,sa,16));
    struct vm_musl_iovec datav={buf,4};struct vm_musl_msghdr datam={.name=P(peer),.namelen=16,.iov=P(&datav),.iovlen=1};
    assert(S(212,9,P(&datam),0,0,0,0)==4&&!memcmp(buf,"echo",4)&&datam.namelen==16);
    extern uint32_t __vibe_dns_server(void);
    assert(__vibe_dns_server()==0x0a000203);
    assert(S(178,0,0,0,0,0,0)==65537&&last==VM_SYS_THREAD_GETTID);
    assert(S(96,P(&word),0,0,0,0,0)==65537&&last==VM_SYS_THREAD_SETTID&&aa==(uint64_t)P(&word));
    assert(S(130,65537,10,0,0,0,0)==0&&last==VM_SYS_THREAD_SIGNAL);
    assert(S(131,4,65537,10,0,0,0)==0&&last==VM_SYS_THREAD_SIGNAL);
    assert(S(124,0,0,0,0,0,0)==0&&last==VM_SYS_THREAD_YIELD);
    assert(S(93,7,0,0,0,0,0)==0&&last==VM_SYS_THREAD_EXIT&&aa==7);
    assert(S(94,8,0,0,0,0,0)==0&&last==VM_SYS_THREAD_EXIT_GROUP&&aa==8);
    assert(S(19,7,1|04000|02000000,0,0,0,0)==96&&last==VM_SYS_EVENTFD&&bb==(VM_O_NONBLOCK|VM_O_CLOEXEC));
    assert(S(85,1,04000,0,0,0,0)==97&&last==VM_SYS_TIMERFD);
    assert(S(85,0,0,0,0,0,0)==-95);
    struct vm_timer_spec spec={0,0,0,50};
    assert(S(86,97,1,P(&spec),0,0,0)==0&&last==VM_SYS_TIMERFD_SET);
    assert(S(87,97,P(&spec),0,0,0,0)==0&&spec.value_ns==50);
    uint64_t fdset[2]={0,UINT64_C(1)<<32};
    assert(S(72,97,P(fdset),0,0,P(&zero),0)==1&&fdset[0]==0&&fdset[1]==(UINT64_C(1)<<32));
    assert(S(222,0,8192,3,2,8,4096)==0x82000000&&last==VM_SYS_FILE_MAP_PRIVATE);
    unsigned char un[6]={1,0,0,'v',0,'m'};
    assert(S(198,1,1|04000,0,0,0,0)==10&&last==VM_SYS_LOCAL_CREATE);
    assert(S(200,10,P(un),sizeof un,0,0,0)==0&&last==VM_SYS_LOCAL_BIND);
    assert(S(201,10,8,0,0,0,0)==0&&last==VM_SYS_LOCAL_LISTEN);
    assert(S(203,10,P(un),sizeof un,0,0,0)==0&&last==VM_SYS_LOCAL_CONNECT);
    salen=3;assert(S(205,10,P(peer),P(&salen),0,0,0)==0&&salen==6&&!memcmp(peer,un,3));
    salen=sizeof peer;assert(S(242,10,P(peer),P(&salen),02000000,0,0)==11&&salen==6&&!memcmp(peer,un,6));
    puts("[HOST MUSL] PASS high fd_set, eventfd/timerfd, local address and private mapping dispatch");
    puts("[HOST MUSL] PASS AF_INET address wire, nonblocking connect, UDP send/recvmsg, DNS and thread syscall dispatch");
    puts("[HOST MUSL] PASS SCM_RIGHTS scatter/gather, cmsg validation, truncation and memfd mapping");
    puts("[HOST MUSL] PASS socketpair, socket flags, send/recv, getsockopt, shutdown and private futex translation");
    puts("[HOST MUSL] PASS syscall translation, negative cases, stat, dirent, I/O, clock, mmap guard flags");
}
