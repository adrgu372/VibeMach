#ifndef VM_SERVICES_H
#define VM_SERVICES_H
#include <stdint.h>
#include "vfs.h"
#include "port_space.h"
#include "abi/process_calls.h"
#include "local-socket.h"
#include "memory-file.h"
#include "net-fd.h"
#include "notify-fd.h"
#include "abi/unix_calls.h"
#define SV_PIPES 8u
#define SV_CAP 512u
#define SV_PIPE_BASE (VF_NODES+1u)
struct sv_pipe {unsigned readers,writers,head,count;unsigned char data[SV_CAP];};
#define SV_PTYS 4u
#define SV_PTY_BASE (SV_PIPE_BASE+SV_PIPES)
struct sv_pty {unsigned refs[2];struct sv_pipe to[2];struct vm_winsize size;struct vm_termios attr;unsigned edit_len,ready,eof,sid,fg_pgid;struct vx_tty tty;unsigned char edit[SV_CAP];};
#define SV_SOCKET_BASE (SV_PTY_BASE+2u*SV_PTYS)
 #define SV_MEMORY_BASE (SV_SOCKET_BASE+2u*SL_PAIRS)
 #define SV_NETFD_BASE (SV_MEMORY_BASE+SM_FILES)
 #define SV_NOTIFY_BASE (SV_NETFD_BASE+NF_FILES)
struct sv_state {struct sv_pipe pipes[SV_PIPES];struct sv_pty ptys[SV_PTYS];struct sl_pair sockets[SL_PAIRS];struct sm_file memory[SM_FILES];struct vp_pool *mem_pool;struct nf_socket internet[NF_FILES];struct vn_net *net;struct nd_object notify[ND_FILES];struct sv_port_space names;unsigned pipe_waits,port_waits;void (*tty_signal)(unsigned sid,unsigned pgid,unsigned sig);};
/* All functions serialized by scheduler lock. Pipe descriptors are a
 * disjoint namespace; never dereference them as VFS node indices. */
static inline int sv_ispipe(unsigned node){return node>=SV_PIPE_BASE&&node<SV_PIPE_BASE+SV_PIPES;}
static inline int sv_ispty(unsigned node){return node>=SV_PTY_BASE&&node<SV_PTY_BASE+2*SV_PTYS;}
static inline int sv_issocket(unsigned node){return node>=SV_SOCKET_BASE&&node<SV_SOCKET_BASE+2u*SL_PAIRS;}
static inline unsigned sv_socket_side(unsigned node){return (node-SV_SOCKET_BASE)%2u;}
static inline struct sl_pair *sv_socket_get(struct sv_state *s,unsigned node){return sv_issocket(node)?&s->sockets[(node-SV_SOCKET_BASE)/2u]:0;}
static inline int sv_ismemory(unsigned node){return node>=SV_MEMORY_BASE&&node<SV_MEMORY_BASE+SM_FILES;}
static inline struct sm_file *sv_memory_get(struct sv_state *s,unsigned node){return sv_ismemory(node)?&s->memory[node-SV_MEMORY_BASE]:0;}
static inline int sv_memfd(struct sv_state *s,struct vf_table *t){
    unsigned f=0,m=0;
    while(f<VF_FDS&&t->fd[f].node)f++;
    if(f==VF_FDS)return -24;
    while(m<SM_FILES&&s->memory[m].refs)m++;
    if(m==SM_FILES)return -23;
    s->memory[m].refs=1;
    t->fd[f]=(struct vf_fd){SV_MEMORY_BASE+m,VF_READ|VF_WRITE,0};return (int)f;
}
static inline int sv_isnetfd(unsigned node){return node>=SV_NETFD_BASE&&node<SV_NETFD_BASE+NF_FILES;}
static inline struct nf_socket *sv_netfd_get(struct sv_state *s,unsigned node){return sv_isnetfd(node)?&s->internet[node-SV_NETFD_BASE]:0;}
static inline int sv_netfd(struct sv_state *s,struct vf_table *t,unsigned type){
    if(type!=1&&type!=2)return -94;unsigned fd=0,n=0;
    while(fd<VF_FDS&&t->fd[fd].node)fd++;if(fd==VF_FDS)return -24;
    while(n<NF_FILES&&s->internet[n].refs)n++;if(n==NF_FILES)return -23;
    s->internet[n]=(struct nf_socket){.refs=1,.type=type,.owner=NF_OWNER_BASE+n};
    t->fd[fd]=(struct vf_fd){SV_NETFD_BASE+n,VF_READ|VF_WRITE,0};return (int)fd;
}
static inline int sv_isnotify(unsigned node){return node>=SV_NOTIFY_BASE&&node<SV_NOTIFY_BASE+ND_FILES;}
static inline struct nd_object *sv_notify_get(struct sv_state *s,unsigned node){return sv_isnotify(node)?&s->notify[node-SV_NOTIFY_BASE]:0;}
static inline int sv_notify_new(struct sv_state *s,struct vf_table *t,unsigned kind,uint64_t value,unsigned semaphore){
    if((kind!=ND_EVENT&&kind!=ND_TIMER)||(kind==ND_TIMER&&(value||semaphore))||value>ND_MAX_COUNT||semaphore>1)return -22;
    unsigned fd=0,n=0;
    while(fd<VF_FDS&&t->fd[fd].node)fd++;if(fd==VF_FDS)return -24;
    while(n<ND_FILES&&s->notify[n].refs)n++;if(n==ND_FILES)return -23;
    s->notify[n]=(struct nd_object){.count=value,.kind=kind,.refs=1,.semaphore=semaphore};
    t->fd[fd]=(struct vf_fd){SV_NOTIFY_BASE+n,VF_READ|VF_WRITE,0};return (int)fd;
}
static inline int sv_isstream(unsigned node){return sv_ispipe(node)||sv_ispty(node)||sv_issocket(node)||sv_isnetfd(node)||sv_isnotify(node);}
static inline int sv_socketpair(struct sv_state *s,struct vf_table *t,unsigned out[2]){
    unsigned n=0,p;
    for(unsigned i=0;i<VF_FDS&&n<2;i++)if(!t->fd[i].node)out[n++]=i;
    if(n!=2)return -24;
    for(p=0;p<SL_PAIRS;p++)if(!s->sockets[p].refs[0]&&!s->sockets[p].refs[1])break;
    if(p==SL_PAIRS)return -23;
    sl_init(&s->sockets[p]);
    for(unsigned side=0;side<2;side++)t->fd[out[side]]=(struct vf_fd){SV_SOCKET_BASE+2*p+side,VF_READ|VF_WRITE,0};
    return 0;
}
static inline int sv_local_new(struct sv_state *s,struct vf_table *t){
    unsigned f=0,id=0;while(f<VF_FDS&&t->fd[f].node)f++;if(f==VF_FDS)return -24;
    while(id<SL_PAIRS&&(s->sockets[id].refs[0]||s->sockets[id].refs[1]))id++;if(id==SL_PAIRS)return -23;
    struct sl_pair *p=&s->sockets[id];sl_init(p);p->refs[1]=0;p->mode=SL_NEW;
    t->fd[f]=(struct vf_fd){SV_SOCKET_BASE+2*id,VF_READ|VF_WRITE,0};return (int)f;
}
static inline int sv_local_accept(struct sv_state *s,struct vf_table *t,unsigned node,struct vm_local_addr *peer){
    struct sl_pair *p=sv_socket_get(s,node);if(!p||sv_socket_side(node)||p->mode!=SL_LISTEN)return -22;
    unsigned f=0;while(f<VF_FDS&&t->fd[f].node)f++;if(f==VF_FDS)return -24;
    int id=sl_take(p);if(id<0)return id;
    t->fd[f]=(struct vf_fd){SV_SOCKET_BASE+2*(unsigned)id+1,VF_READ|VF_WRITE,0};
    if(peer)*peer=s->sockets[id].address[0];return (int)f;
}
static inline unsigned sv_pty_side(unsigned node){return (node-SV_PTY_BASE)%2;}
static inline struct sv_pty *sv_pty_get(struct sv_state *s,unsigned node){return sv_ispty(node)?&s->ptys[(node-SV_PTY_BASE)/2]:0;}
static inline struct sv_pipe *sv_pipe_get(struct sv_state *s,unsigned node){return sv_ispipe(node)?&s->pipes[node-SV_PIPE_BASE]:0;}
static inline int sv_pipe_new(struct sv_state *s,struct vf_table *t,unsigned out[2]){
 unsigned n=0,p;for(unsigned i=0;i<VF_FDS&&n<2;i++)if(!t->fd[i].node)out[n++]=i;if(n!=2)return -24;
 for(p=0;p<SV_PIPES;p++)if(!s->pipes[p].readers&&!s->pipes[p].writers)break;if(p==SV_PIPES)return -28;
 s->pipes[p]=(struct sv_pipe){.readers=1,.writers=1};t->fd[out[0]]=(struct vf_fd){SV_PIPE_BASE+p,VF_READ,0};t->fd[out[1]]=(struct vf_fd){SV_PIPE_BASE+p,VF_WRITE,0};return 0;
}
static inline int sv_pty_new(struct sv_state *s,struct vf_table *t,unsigned out[2]){
 unsigned n=0,p;for(unsigned i=0;i<VF_FDS&&n<2;i++)if(!t->fd[i].node)out[n++]=i;if(n!=2)return -24;
 for(p=0;p<SV_PTYS;p++)if(!s->ptys[p].refs[0]&&!s->ptys[p].refs[1])break;if(p==SV_PTYS)return -28;
 struct vx_tty raw={.iflag=0,.oflag=0,.cflag=0xbf,.lflag=0,.line=0,.cc={3,28,127,21,4,0,1,0,17,19,26}};
 s->ptys[p]=(struct sv_pty){.refs={1,1},.size={24,80,0,0},.attr={0,127,21,4,0},.tty=raw};for(unsigned i=0;i<2;i++){s->ptys[p].to[i].readers=s->ptys[p].to[i].writers=1;t->fd[out[i]]=(struct vf_fd){SV_PTY_BASE+2*p+i,VF_READ|VF_WRITE,0};}return 0;
}
static inline int sv_tty_getsize(struct sv_state *s,unsigned node,struct vm_winsize *out){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;*out=q->size;return 0;}
static inline int sv_tty_setsize(struct sv_state *s,unsigned node,const struct vm_winsize *size){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;if(!size->rows||!size->cols)return -22;q->size=*size;return 0;}
static inline int sv_tty_getattr(struct sv_state *s,unsigned node,struct vm_termios *out){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;*out=q->attr;return 0;}
static inline void sv_pty_sync_tty(struct sv_pty *q){
 struct vx_tty *t=&q->tty;
 t->iflag=(q->attr.flags&VM_TTY_ICRNL)?0x100:0;
 t->oflag=(q->attr.flags&VM_TTY_ONLCR)?5:0;
 t->cflag=0xbf;t->line=0;
 t->lflag=((q->attr.flags&VM_TTY_ICANON)?(2|1|0x8000):0)|((q->attr.flags&VM_TTY_ECHO)?8:0);
 for(unsigned i=0;i<19;i++)t->cc[i]=0;
 t->cc[0]=3;t->cc[1]=28;t->cc[2]=q->attr.erase;t->cc[3]=q->attr.kill;t->cc[4]=q->attr.eof;
 t->cc[6]=1;t->cc[8]=17;t->cc[9]=19;t->cc[10]=26;
}
static inline void sv_pty_sync_attr(struct sv_pty *q){
 struct vx_tty *t=&q->tty;
 q->attr.flags=((t->iflag&0x100)?VM_TTY_ICRNL:0)|((t->oflag&4)?VM_TTY_ONLCR:0)|((t->lflag&2)?VM_TTY_ICANON:0)|((t->lflag&8)?VM_TTY_ECHO:0);
 q->attr.erase=t->cc[2]?t->cc[2]:127;q->attr.kill=t->cc[3]?t->cc[3]:21;q->attr.eof=t->cc[4]?t->cc[4]:4;q->attr.reserved=0;
}
static inline int sv_tty_setattr(struct sv_state *s,unsigned node,const struct vm_termios *attr){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;if(attr->flags&~VM_TTY_FLAGS||attr->reserved||!attr->erase||!attr->kill||!attr->eof||attr->erase==attr->kill||attr->erase==attr->eof||attr->kill==attr->eof)return -22;
 if(((attr->flags^q->attr.flags)&VM_TTY_ICANON)&&(q->to[1].count||q->ready||q->edit_len))return -16;q->attr=*attr;sv_pty_sync_tty(q);return 0;}
static inline int sv_pty_dup(struct sv_state *s,const struct vf_fd *src,struct vf_fd *dst,unsigned flags){
 struct sv_pty *q=sv_pty_get(s,src->node);if(!q||!flags||(flags&~src->flags)||dst->node||!q->refs[sv_pty_side(src->node)])return -9;
 q->refs[sv_pty_side(src->node)]++;*dst=(struct vf_fd){src->node,flags,0};return 0;
}
static inline void sv_drop(struct sv_state *s,struct vf_fd *d){struct nd_object *nd=sv_notify_get(s,d->node);if(nd){nd_drop(nd);*d=(struct vf_fd){0};return;}struct nf_socket *inet=sv_netfd_get(s,d->node);if(inet){nf_drop(inet,s->net);*d=(struct vf_fd){0};return;}struct sm_file *mem=sv_memory_get(s,d->node);if(mem){sm_drop(mem,s->mem_pool);*d=(struct vf_fd){0};return;}struct sl_pair *sock=sv_socket_get(s,d->node);if(sock){unsigned side=sv_socket_side(d->node);if(!side&&sock->refs[0]==1&&sock->mode==SL_LISTEN)while(sock->pending){int id=sl_take(sock);if(id>=0)sl_drop(&s->sockets[id],1);}sl_drop(sock,side);*d=(struct vf_fd){0};return;}struct sv_pty *q=sv_pty_get(s,d->node);if(q){unsigned side=sv_pty_side(d->node);if(q->refs[side]&&!--q->refs[side]){q->to[side].readers=0;q->to[side^1].writers=0;}if(!q->refs[0]&&!q->refs[1])*q=(struct sv_pty){0};*d=(struct vf_fd){0};return;}struct sv_pipe *p=sv_pipe_get(s,d->node);if(p){if(d->flags==VF_READ&&p->readers)p->readers--;if(d->flags==VF_WRITE&&p->writers)p->writers--;if(!p->readers&&!p->writers)*p=(struct sv_pipe){0};}*d=(struct vf_fd){0};}
static inline int sv_dup_writer(struct sv_state *s,const struct vf_fd *src,struct vf_fd *dst){struct sv_pipe *p=sv_pipe_get(s,src->node);if(!p||src->flags!=VF_WRITE||!p->writers||dst->node)return -9;p->writers++;*dst=*src;return 0;}
static inline int sv_pipe_read(struct sv_pipe *p,unsigned char *out,unsigned n){if(!n)return 0;if(!p->count)return p->writers?-11:0;if(n>p->count)n=p->count;for(unsigned i=0;i<n;i++)out[i]=p->data[(p->head+i)%SV_CAP];p->head=(p->head+n)%SV_CAP;p->count-=n;return (int)n;}
static inline int sv_pipe_write(struct sv_pipe *p,const unsigned char *in,unsigned n){if(!n)return 0;if(!p->readers)return -32;if(p->count==SV_CAP)return -11;if(n>SV_CAP-p->count)n=SV_CAP-p->count;for(unsigned i=0;i<n;i++)p->data[(p->head+p->count+i)%SV_CAP]=in[i];p->count+=n;return (int)n;}
/* Canonical input holds at most one complete record. When it is pending,
 * the master gets backpressure; an empty EOF record is delivered exactly once.
 * Reserve the last byte for newline. Closing the master delivers a partial line. */
static inline int sv_pty_read(struct sv_pty *q,unsigned side,unsigned char *out,unsigned n){
 if(side==0||!(q->attr.flags&VM_TTY_ICANON))return sv_pipe_read(&q->to[side],out,n);
 if(!n)return 0;
 if(!q->ready){if(q->refs[0])return -11;if(!q->edit_len)return 0;unsigned len=n<q->edit_len?n:q->edit_len;for(unsigned i=0;i<len;i++)out[i]=q->edit[i];for(unsigned i=len;i<q->edit_len;i++)q->edit[i-len]=q->edit[i];q->edit_len-=len;return (int)len;}
 if(q->eof){q->ready=q->eof=0;return 0;}
 int r=sv_pipe_read(&q->to[1],out,n);if(!q->to[1].count)q->ready=0;return r;
}
static inline unsigned sv_echo_bytes(const struct sv_pty *q,unsigned char c){return c=='\n'&&(q->attr.flags&VM_TTY_ONLCR)?2:1;}
static inline void sv_echo_char(struct sv_pty *q,unsigned char c){if(c=='\n'&&(q->attr.flags&VM_TTY_ONLCR)){unsigned char cr='\r';sv_pipe_write(&q->to[0],&cr,1);}sv_pipe_write(&q->to[0],&c,1);}
static inline int sv_pty_write(struct sv_state *s,struct sv_pty *q,unsigned side,const unsigned char *in,unsigned n){
 if(!n)return 0;if(!q->refs[side^1])return -32;
 if(side==1){if(!(q->attr.flags&VM_TTY_ONLCR))return sv_pipe_write(&q->to[0],in,n);unsigned done=0;while(done<n){if(SV_CAP-q->to[0].count<sv_echo_bytes(q,in[done]))break;sv_echo_char(q,in[done++]);}return done?(int)done:-11;}
 if(!(q->attr.flags&(VM_TTY_ICANON|VM_TTY_ICRNL|VM_TTY_ECHO)))return sv_pipe_write(&q->to[1],in,n);
 unsigned done=0;while(done<n){
  unsigned char c=in[done];if(c=='\r'&&(q->attr.flags&VM_TTY_ICRNL))c='\n';
  unsigned echo=0,canon=q->attr.flags&VM_TTY_ICANON;
  if(canon&&(q->tty.lflag&1)&&(c==3||c==28||c==26)){
   unsigned sig=c==3?2:c==28?3:20;
   q->edit_len=0;q->ready=q->eof=0;q->to[1].count=0;
   if(q->attr.flags&VM_TTY_ECHO){unsigned char msg[3]={'^',(unsigned char)(c==3?'C':c==28?'\\':'Z'),'\n'};for(unsigned j=0;j<3;j++)if(SV_CAP-q->to[0].count>=sv_echo_bytes(q,msg[j]))sv_echo_char(q,msg[j]);}
   if(s&&s->tty_signal&&q->fg_pgid)s->tty_signal(q->sid,q->fg_pgid,sig);
   done++;continue;
  }
  if(canon&&q->ready)break;
  if(canon&&(c==q->attr.erase||c==q->attr.kill)){
   unsigned erase=c==q->attr.kill?q->edit_len:(q->edit_len?1u:0u);
   /* Kill echoes one newline, erase echoes backspace-space-backspace. */
   if(q->attr.flags&VM_TTY_ECHO)echo=c==q->attr.kill?sv_echo_bytes(q,'\n'):(erase?3:0);
   if(echo>SV_CAP-q->to[0].count)break;
   q->edit_len-=erase;if(echo){if(c==q->attr.kill)sv_echo_char(q,'\n');else sv_pipe_write(&q->to[0],(const unsigned char*)"\b \b",3);}done++;continue;
  }
  if(canon&&c==q->attr.eof){q->ready=1;q->eof=!q->edit_len;if(q->edit_len)sv_pipe_write(&q->to[1],q->edit,q->edit_len);q->edit_len=0;done++;continue;}
  if(canon&&c!='\n'&&q->edit_len==SV_CAP-1){done++;continue;}
  if(!canon&&q->to[1].count==SV_CAP)break;
  if(q->attr.flags&VM_TTY_ECHO)echo=sv_echo_bytes(q,c);
  if(echo>SV_CAP-q->to[0].count)break;
  if(canon){q->edit[q->edit_len++]=c;if(c=='\n'){sv_pipe_write(&q->to[1],q->edit,q->edit_len);q->edit_len=0;q->ready=1;}}
  else sv_pipe_write(&q->to[1],&c,1);
  if(echo)sv_echo_char(q,c);done++;
 }
 return done?(int)done:-11;
}
static inline int sv_stream_read(struct sv_state *s,unsigned node,unsigned char *out,unsigned n){
 struct sl_pair *sock=sv_socket_get(s,node);if(sock)return sl_read(sock,sv_socket_side(node),out,n,0);
 struct sv_pty *q=sv_pty_get(s,node);if(q)return sv_pty_read(q,sv_pty_side(node),out,n);
 struct sv_pipe *p=sv_pipe_get(s,node);return p?sv_pipe_read(p,out,n):-9;
}
static inline int sv_stream_write(struct sv_state *s,unsigned node,const unsigned char *in,unsigned n){
 struct sl_pair *sock=sv_socket_get(s,node);if(sock)return sl_write(sock,sv_socket_side(node),in,n);
 struct sv_pty *q=sv_pty_get(s,node);if(q)return sv_pty_write(s,q,sv_pty_side(node),in,n);
 struct sv_pipe *p=sv_pipe_get(s,node);return p?sv_pipe_write(p,in,n):-9;
}
static inline int64_t sv_port_new(struct sv_state *s, unsigned proc) {
    return sv_new_port(&s->names, proc);
}
static inline int64_t sv_port_grant(struct sv_state *s, unsigned from, unsigned to, uint64_t h) {
    return sv_grant_right(&s->names, from, to, h, SV_RECEIVE);
}
static inline int sv_port_send(struct sv_state *s, unsigned proc, uint64_t h, uint64_t value) {
    return sv_send_port(&s->names, proc, h, value);
}
static inline int sv_port_recv(struct sv_state *s, unsigned proc, uint64_t h, uint64_t *value) {
    return sv_recv_port(&s->names, proc, h, value);
}
static inline int sv_port_destroy(struct sv_state *s, unsigned proc, uint64_t h) {
    return sv_destroy_port(&s->names, proc, h);
}
static inline void sv_proc_close(struct sv_state *s, struct vf_table *t, unsigned proc) {
    for (unsigned f = 0; f < VF_FDS; f++) sv_drop(s, &t->fd[f]);
    sv_drop_names(&s->names, proc);
}
#endif
