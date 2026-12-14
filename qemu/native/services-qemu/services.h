#ifndef VM_SERVICES_H
#define VM_SERVICES_H
#include <stdint.h>
#include "vfs.h"
#include "port_space.h"
#include "abi/process_calls.h"
#define SV_PIPES 8u
#define SV_CAP 512u
#define SV_PIPE_BASE (VF_NODES+1u)
struct sv_pipe {unsigned readers,writers,head,count;unsigned char data[SV_CAP];};
#define SV_PTYS 4u
#define SV_PTY_BASE (SV_PIPE_BASE+SV_PIPES)
struct sv_pty {unsigned refs[2];struct sv_pipe to[2];struct vm_winsize size;struct vm_termios attr;unsigned edit_len,ready,eof;unsigned char edit[SV_CAP];};
struct sv_state {struct sv_pipe pipes[SV_PIPES];struct sv_pty ptys[SV_PTYS];struct sv_port_space names;unsigned pipe_waits,port_waits;};
/* All functions serialized by scheduler lock. Pipe descriptors are a
 * disjoint namespace; never dereference them as VFS node indices. */
static inline int sv_ispipe(unsigned node){return node>=SV_PIPE_BASE&&node<SV_PIPE_BASE+SV_PIPES;}
static inline int sv_ispty(unsigned node){return node>=SV_PTY_BASE&&node<SV_PTY_BASE+2*SV_PTYS;}
static inline int sv_isstream(unsigned node){return sv_ispipe(node)||sv_ispty(node);}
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
 s->ptys[p]=(struct sv_pty){.refs={1,1},.size={24,80,0,0},.attr={0,127,21,4,0}};for(unsigned i=0;i<2;i++){s->ptys[p].to[i].readers=s->ptys[p].to[i].writers=1;t->fd[out[i]]=(struct vf_fd){SV_PTY_BASE+2*p+i,VF_READ|VF_WRITE,0};}return 0;
}
static inline int sv_tty_getsize(struct sv_state *s,unsigned node,struct vm_winsize *out){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;*out=q->size;return 0;}
static inline int sv_tty_setsize(struct sv_state *s,unsigned node,const struct vm_winsize *size){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;if(!size->rows||!size->cols)return -22;q->size=*size;return 0;}
static inline int sv_tty_getattr(struct sv_state *s,unsigned node,struct vm_termios *out){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;*out=q->attr;return 0;}
static inline int sv_tty_setattr(struct sv_state *s,unsigned node,const struct vm_termios *attr){struct sv_pty *q=sv_pty_get(s,node);if(!q||!q->refs[sv_pty_side(node)])return -25;if(attr->flags&~VM_TTY_FLAGS||attr->reserved||!attr->erase||!attr->kill||!attr->eof||attr->erase==attr->kill||attr->erase==attr->eof||attr->kill==attr->eof)return -22;
 if(((attr->flags^q->attr.flags)&VM_TTY_ICANON)&&(q->to[1].count||q->ready||q->edit_len))return -16;q->attr=*attr;return 0;}
static inline int sv_pty_dup(struct sv_state *s,const struct vf_fd *src,struct vf_fd *dst,unsigned flags){
 struct sv_pty *q=sv_pty_get(s,src->node);if(!q||!flags||(flags&~src->flags)||dst->node||!q->refs[sv_pty_side(src->node)])return -9;
 q->refs[sv_pty_side(src->node)]++;*dst=(struct vf_fd){src->node,flags,0};return 0;
}
static inline void sv_drop(struct sv_state *s,struct vf_fd *d){struct sv_pty *q=sv_pty_get(s,d->node);if(q){unsigned side=sv_pty_side(d->node);if(q->refs[side]&&!--q->refs[side]){q->to[side].readers=0;q->to[side^1].writers=0;}if(!q->refs[0]&&!q->refs[1])*q=(struct sv_pty){0};*d=(struct vf_fd){0};return;}struct sv_pipe *p=sv_pipe_get(s,d->node);if(p){if(d->flags==VF_READ&&p->readers)p->readers--;if(d->flags==VF_WRITE&&p->writers)p->writers--;if(!p->readers&&!p->writers)*p=(struct sv_pipe){0};}*d=(struct vf_fd){0};}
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
static inline int sv_pty_write(struct sv_pty *q,unsigned side,const unsigned char *in,unsigned n){
 if(!n)return 0;if(!q->refs[side^1])return -32;
 if(side==1){if(!(q->attr.flags&VM_TTY_ONLCR))return sv_pipe_write(&q->to[0],in,n);unsigned done=0;while(done<n){if(SV_CAP-q->to[0].count<sv_echo_bytes(q,in[done]))break;sv_echo_char(q,in[done++]);}return done?(int)done:-11;}
 if(!(q->attr.flags&(VM_TTY_ICANON|VM_TTY_ICRNL|VM_TTY_ECHO)))return sv_pipe_write(&q->to[1],in,n);
 unsigned done=0;while(done<n){
  unsigned char c=in[done];if(c=='\r'&&(q->attr.flags&VM_TTY_ICRNL))c='\n';
  unsigned echo=0,canon=q->attr.flags&VM_TTY_ICANON;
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
 struct sv_pty *q=sv_pty_get(s,node);if(q)return sv_pty_read(q,sv_pty_side(node),out,n);
 struct sv_pipe *p=sv_pipe_get(s,node);return p?sv_pipe_read(p,out,n):-9;
}
static inline int sv_stream_write(struct sv_state *s,unsigned node,const unsigned char *in,unsigned n){
 struct sv_pty *q=sv_pty_get(s,node);if(q)return sv_pty_write(q,sv_pty_side(node),in,n);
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
