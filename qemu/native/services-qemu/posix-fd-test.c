/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include "posix-fd.h"
static struct pf_state fd;
static struct sv_state sv;
static struct vf_table t[SV_TASKS];
int main(void){
    t[0].fd[0]=(struct vf_fd){1,VF_READ,5};
    assert(pf_dup(&fd,&sv,&t[0],&t[0],0,0,0,1,1)==1);
    struct pf_ofd *o=pf_get(&fd,&t[0],0,0);
    assert(o==pf_get(&fd,&t[0],0,1)&&o->refs==2);
    assert(pf_fcntl(&fd,&sv,&t[0],0,1,VM_F_GETFD,0)==1);
    assert(pf_fcntl(&fd,&sv,&t[0],0,0,VM_F_GETFD,0)==0);
    t[0].fd[1].pos=17;pf_commit(o,&t[0].fd[1]);pf_sync(o,&t[0].fd[0]);assert(t[0].fd[0].pos==17);
    assert(pf_dup(&fd,&sv,&t[0],&t[1],0,1,0,0,0)==0&&o->refs==3);
    assert(pf_fcntl(&fd,&sv,&t[1],1,0,VM_F_SETFL,VM_FL_NONBLOCK)==0);
    assert(pf_fcntl(&fd,&sv,&t[0],0,1,VM_F_GETFL,0)==VM_FL_NONBLOCK);
    pf_exec(&fd,&sv,&t[0],0);assert(t[0].fd[0].node&&!t[0].fd[1].node&&o->refs==2);
    pf_close_all(&fd,&sv,&t[0],0);assert(o->refs==1);
    pf_close_all(&fd,&sv,&t[1],1);assert(!o->refs);
    unsigned ends[2];assert(!sv_pipe_new(&sv,&t[0],ends));
    unsigned r=ends[0],w=ends[1],node=t[0].fd[r].node;
    struct sv_pipe *pipe=sv_pipe_get(&sv,node);
    assert(pf_dup(&fd,&sv,&t[0],&t[1],0,1,r,r,0)==(int)r);
    assert(pf_dup(&fd,&sv,&t[0],&t[1],0,1,w,w,0)==(int)w);
    assert(pipe->readers==2&&pipe->writers==2);
    assert(pf_stream_poll(&sv,&t[0].fd[r])==0);
    assert(pf_stream_poll(&sv,&t[0].fd[w])==VM_POLLOUT);
    pf_close(&fd,&sv,&t[0],0,w);pf_close(&fd,&sv,&t[1],1,r);
    assert(pipe->readers==1&&pipe->writers==1);
    assert(sv_pipe_write(pipe,(const unsigned char*)"X",1)==1);
    assert(pf_stream_poll(&sv,&t[0].fd[r])==VM_POLLIN);
    pf_close(&fd,&sv,&t[1],1,w);
    assert(pf_stream_poll(&sv,&t[0].fd[r])==(VM_POLLIN|VM_POLLHUP));
    unsigned char c;assert(sv_pipe_read(pipe,&c,1)==1&&c=='X');
    assert(sv_pipe_read(pipe,&c,1)==0);
    pf_close(&fd,&sv,&t[0],0,r);assert(!pipe->readers&&!pipe->writers);
    assert(!sv_pty_new(&sv,&t[0],ends));
    assert(pf_dup(&fd,&sv,&t[0],&t[0],0,0,ends[1],5,0)==5);
    struct sv_pty *pty=sv_pty_get(&sv,t[0].fd[5].node);assert(pty->refs[1]==2);
    assert(pf_dup(&fd,&sv,&t[0],&t[0],0,0,ends[0],5,0)==5);assert(pty->refs[1]==1&&pty->refs[0]==2);
    pf_close_all(&fd,&sv,&t[0],0);assert(!pty->refs[0]&&!pty->refs[1]);
    /* Exhaust all available descriptor slots and then release them. */
    for(unsigned p=0;p<SV_TASKS;p++)for(unsigned f=0;f<VF_FDS;f++){
        t[p].fd[f]=(struct vf_fd){1,VF_READ,f};
        assert(pf_get(&fd,&t[p],p,f));
    }
    assert(pf_fcntl(&fd,&sv,&t[0],0,0,VM_F_DUPFD,0)==-24);
    for(unsigned p=0;p<SV_TASKS;p++)pf_close_all(&fd,&sv,&t[p],p);
    for(unsigned n=0;n<PF_COUNT;n++)assert(!fd.ofd[n].refs);
    puts("[HOST POSIX] PASS shared offsets, shared flags, CLOEXEC, replacement, pipe EOF, PTY refs, descriptor exhaustion");
}
