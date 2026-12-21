/* SPDX-License-Identifier: GPL-3.0-only
 * EL0 signal delivery, AArch64 musl wire layouts and session state.
 * All access serialized by the scheduler lock. */
#include "abi/unix_calls.h"
#include "signal-queue.h"
#define VX_FIXED (VX_BIT(9)|VX_BIT(19))
#define VX_STOP (VX_BIT(19)|VX_BIT(20)|VX_BIT(21)|VX_BIT(22))
struct vx_signal {
    struct vx_action action[65];
    struct vx_stack alt;
    uint64_t blocked,saved,waiting,deadline,alarm,interval;
    unsigned suspending,wait_active,poll_active,pgid,sid,executed,stopped,stop_event,continued,job_added_hold;
    struct vx_pending pending;
};
static struct vx_signal vx[VM_THREADS];
static struct vx_pending vx_process_pending[VM_PROCS];
static void vx_reset_process(unsigned p){vx_process_pending[p]=(struct vx_pending){0};}
struct vx_terminal {
    struct vx_tty tty;
    unsigned foreground,active,n,ready,eof;
    unsigned char buf[512];
};
static struct vx_terminal terminals[VM_PROCS+1];
static int64_t posix_poll(unsigned i,uint64_t address,uint64_t count);
static unsigned vx_fault_sig(unsigned i){
    unsigned ec=(unsigned)(threads[i].esr>>26)&63u;
    return ec==0x24||ec==0x20?11:ec==0x3c?5:ec==0x2c?8:ec==0x22||ec==0x26?7:4;
}
static int vx_is_task(unsigned i){
    return (i==0||life[i].kind==1)&&sched.thread[i].state!=FREE;
}
static unsigned vx_pid(unsigned i){return sched.thread[i].proc+1;}
static int vx_is_live(unsigned i){return (vx_is_task(i)||is_posix_worker(i))&&sched.thread[i].state!=FREE&&sched.thread[i].state!=DONE&&sched.thread[i].state!=FAULT&&!sched.thread[i].cancelled;}
static void vx_set_action(unsigned i,unsigned n,struct vx_action a){
    unsigned p=sched.thread[i].proc;
    for(unsigned j=0;j<VM_THREADS;j++)if(sched.thread[j].proc==p&&(j==proc_leader(p)||is_posix_worker(j)))vx[j].action[n]=a;
}
static void vx_new(unsigned i){
    unsigned pid=vx_pid(i);
    vx_reset_process(sched.thread[i].proc);memset(&vx[i],0,sizeof(vx[i]));vx[i].pgid=vx[i].sid=pid;vx[i].alt.flags=2;
    terminals[pid]=(struct vx_terminal){.foreground=pid,
      .tty={.iflag=256,.oflag=5,.cflag=0xbf,.lflag=11,.cc={3,28,127,21,4,0,1,0,17,19,26}}};
}
static void vx_clone(unsigned i,unsigned parent){
    struct vx_signal *s=&vx[i],*from=&vx[parent];
    memset(s,0,sizeof(*s));s->sid=from->sid;s->pgid=from->pgid;
    s->blocked=from->blocked;s->alt=from->alt;
    memcpy(s->action,from->action,sizeof(s->action));
}
static void vx_exec(unsigned i){
    struct vx_signal *s=&vx[i];
    for(unsigned n=1;n<=64;n++)if(s->action[n].handler!=1)s->action[n]=(struct vx_action){0};
    s->alt=(struct vx_stack){.flags=2};s->executed=1;s->poll_active=s->suspending=s->wait_active=0;
}
static int vx_default_ignore(unsigned n){return n==17||n==18||n==23||n==28;}
static int vx_process_queue(unsigned p,unsigned n,unsigned sender,int code,uint64_t val);
static uint64_t vx_pending_bits(unsigned i){return vx[i].pending.bits|vx_process_pending[sched.thread[i].proc].bits;}
static int vx_take_for(unsigned i,uint64_t mask,struct vx_info *info){
    return vx_take_combined(&vx[i].pending,&vx_process_pending[sched.thread[i].proc],mask,info);
}
/* Job-control and SIGKILL have process-wide side effects, even when sent
 * through pthread_kill. Keep explicitly suspended native children distinct. */
static void vx_clear_process(unsigned p,uint64_t mask){
    vx_clear(&vx_process_pending[p],mask);
    for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p)vx_clear(&vx[j].pending,mask);
}
static void vx_notice(unsigned leader,unsigned code,unsigned n){
    if(leader&&leader<VM_THREADS&&life[leader].kind==1){
        unsigned parent=life[leader].owner;
        if(!(vx[parent].action[17].flags&1))vx_process_queue(sched.thread[parent].proc,17,vx_pid(leader),(int)code,n);
    }
}
static void vx_stop_process(unsigned p,unsigned n){
    unsigned leader=proc_leader(p);
    for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p){
        if(!vx[j].stopped)vx[j].job_added_hold=!sched.thread[j].suspended;
        vx[j].stopped=n;vm_suspend(&sched,j);
        if(sched.thread[j].state==RUNNING)ipi(1u<<sched.thread[j].owner);
    }
    if(leader<VM_THREADS){vx[leader].stop_event=n;vx[leader].continued=0;vx_notice(leader,5,n);}
}
static int vx_control(unsigned p,unsigned n){
    if(n==9){for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p)cancel_slot(j,n);return 1;}
    if(n==18){
        vx_clear_process(p,VX_STOP);
        unsigned leader=proc_leader(p),resumed=0;
        for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p&&vx[j].stopped){
            vx[j].stopped=0;if(vx[j].job_added_hold)vm_resume(&sched,j);vx[j].job_added_hold=0;resumed=1;
        }
        if(leader<VM_THREADS&&resumed){vx[leader].stopped=0;vx[leader].continued=1;vx[leader].stop_event=0;vx_notice(leader,6,18);}
    }else if(VX_STOP&VX_BIT(n))vx_clear_process(p,VX_BIT(18));
    return 0;
}
static int vx_queue(unsigned i,unsigned n,unsigned sender,int code,uint64_t val){
    if(!n||n>64)return -22;
    if(!vx_is_live(i))return 0;
    struct vx_signal *s=&vx[i];struct vm_slot *slot=&sched.thread[i];
    if(vx_control(slot->proc,n))return 0;
    if(s->action[n].handler==1)return 0;
    if(!s->action[n].handler&&vx_default_ignore(n)&&!(s->blocked&VX_BIT(n))&&!(s->wait_active&&s->waiting&VX_BIT(n)))return 0;
    int r=vx_push(&s->pending,n,sender,code,val);
    if(!r&&slot->state==RUNNING)ipi(1u<<slot->owner);
    return r;
}
static int vx_process_queue(unsigned p,unsigned n,unsigned sender,int code,uint64_t val){
    if(!n||n>64)return -22;
    unsigned leader=proc_leader(p);if(leader==VM_THREADS||!vm_live[p])return -3;
    if(vx_control(p,n))return 0;
    struct vx_action a=vx[leader].action[n];
    if(a.handler==1)return 0;
    if(!a.handler&&vx_default_ignore(n)){
        unsigned needed=0;
        for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p&&
            ((vx[j].blocked&VX_BIT(n))||(vx[j].wait_active&&(vx[j].waiting&VX_BIT(n)))))needed=1;
        if(!needed)return 0;
    }
    int r=vx_push(&vx_process_pending[p],n,sender,code,val);
    if(!r)for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_live(j)&&sched.thread[j].proc==p&&
        sched.thread[j].state==RUNNING&&!(vx[j].blocked&VX_BIT(n)))ipi(1u<<sched.thread[j].owner);
    return r;
}
static int vx_group_exists(unsigned sid,unsigned pg){
    for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_task(j)&&vx[j].sid==sid&&vx[j].pgid==pg)return 1;
    return 0;
}
static void vx_tty_signal(unsigned sid,unsigned pg,unsigned sig){
    if(!pg||!sig||sig>64)return;
    for(unsigned j=0;j<VM_THREADS;j++)if(vx_is_task(j)&&vx[j].sid==sid&&vx[j].pgid==pg)
        vx_process_queue(sched.thread[j].proc,sig,0,128,0);
}
static int vx_group(unsigned i,unsigned op,int pid,int pg){
    struct vx_signal *s=&vx[i];unsigned j=i;
    if((op==154||op==157)&&vm_live[sched.thread[i].proc]>1)return -95;
    if(op==157){
        if(vx_group_exists(s->sid,vx_pid(i)))return -1;
        s->pgid=s->sid=vx_pid(i);terminals[s->sid]=(struct vx_terminal){0};return (int)s->sid;
    }
    if(pid<0||pg<0)return -22;
    if(pid){for(j=0;j<VM_THREADS;j++)if(vx_is_task(j)&&vx_pid(j)==(unsigned)pid)break;if(j==VM_THREADS)return -3;}
    if(op==155)return (int)vx[j].pgid;
    if(op==156)return (int)vx[j].sid;
    if(op!=154)return -22;
    if(j!=i&&(!j||life[j].owner!=i))return -3;
    if(j!=i&&vx[j].executed)return -13;
    if(!pg)pg=(int)vx_pid(j);
    if(vx[j].sid!=s->sid||vx[j].sid==vx_pid(j)||
        ((unsigned)pg!=vx_pid(j)&&!vx_group_exists(s->sid,(unsigned)pg)))return -1;
    vx[j].pgid=(unsigned)pg;return 0;
}
static int vx_send(unsigned i,int64_t pid,uint64_t n,uint64_t queued){
    if(n>64||pid<-(int64_t)VM_PROCS||pid>VM_PROCS)return n>64?-22:-3;
    uint64_t value=0;
    if(queued){
        struct vx_info info;unsigned p=sched.thread[i].proc;
        if(user_check(p,queued,sizeof(info),0))return -14;user_copy(p,queued,&info,sizeof(info),0);value=info.value;
    }
    int rc=-3;
    for(unsigned j=0;j<VM_THREADS;j++){
        if(!vx_is_task(j)||!j)continue;
        if(pid>0&&vx_pid(j)!=(unsigned)pid)continue;
        if(pid==0&&vx[j].pgid!=vx[i].pgid)continue;
        if(pid<-1&&vx[j].pgid!=(unsigned)-pid)continue;
        if(pid==-1&&sched.thread[j].proc==sched.thread[i].proc)continue;
        if(vx[j].sid!=vx[i].sid&&life[j].owner!=proc_leader(sched.thread[i].proc)){if(pid>0)rc=-1;continue;}
        unsigned p=sched.thread[j].proc;
        int r=n?vx_process_queue(p,(unsigned)n,vx_pid(i),queued?-1:0,value):0;
        if(rc)rc=r;
    }return rc;
}
/* Kernel stores no user-controlled privilege bits on return. */
struct vx_frame {
    struct vx_info info;
    uint64_t flags,link;
    struct vx_stack stack;
    uint64_t mask[16],pad;
    uint64_t fault,regs[31],sp,pc,pstate,align;
    uint32_t magic,len,fpsr,fpcr;
    __uint128_t q[32];uint8_t unused[4096-528];
};
_Static_assert(offsetof(struct vx_frame,fault)==128+176,"AArch64 ucontext");
static struct vx_frame signal_frame;
static int vx_onstack(struct vx_signal *s,uint64_t sp){
    return !(s->alt.flags&2)&&sp>=s->alt.addr&&sp-s->alt.addr<s->alt.size;
}
static int vx_text(unsigned p,uint64_t addr){
    return !(addr&3)&&!user_check(p,addr,4,0)&&!(page_desc(p,addr)&UXN);
}
static int vx_return(unsigned i){
    struct native_registers *c=&threads[i].ctx.c;unsigned p=sched.thread[i].proc;
    struct vx_frame *f=&signal_frame;
    if(user_check(p,c->sp,sizeof(*f),0))return -14;
    user_copy(p,c->sp,f,sizeof(*f),0);
    if(!vx_text(p,f->pc)||f->sp<NM_BASE||f->sp>USER_VA_END||f->sp%16)return -14;
    memcpy(c->x,f->regs,sizeof(c->x));c->sp=f->sp;c->pc=f->pc;
    c->pstate=(f->pstate&UINT64_C(0xf0000000))|0x340;
    c->fpsr=f->fpsr;c->fpcr=f->fpcr;memcpy(c->q,f->q,sizeof(c->q));
    vx[i].blocked=f->mask[0]&~VX_FIXED;return 0;
}
static void vx_deliver(unsigned i,unsigned cpu){
    struct vx_signal *s=&vx[i];struct vm_slot *slot=&sched.thread[i];
    struct native_registers *c=&threads[i].ctx.c;
    struct vx_info info;int n;
    while((n=vx_take_for(i,~s->blocked,&info))){
        struct vx_action a=s->action[n];
        if(a.handler==1||(!a.handler&&vx_default_ignore(n)))continue;
        if(!a.handler){
            if(VX_STOP&VX_BIT(n)){
                vx_stop_process(slot->proc,(unsigned)n);
            }else slot->cancelled=(unsigned)n;
            return;
        }
        struct vx_frame *f=&signal_frame;
        int on=vx_onstack(s,c->sp);
        uint64_t top=(a.flags&0x08000000)&&!on&&!(s->alt.flags&2)?s->alt.addr+s->alt.size:c->sp;
        uint64_t sp=(top-sizeof(*f))&~UINT64_C(15);
        if(!vx_text(slot->proc,a.handler)||!vx_text(slot->proc,a.restorer)||
           top<sizeof(*f)||prefault_user(slot->proc,sp,sizeof(*f),1,cpu)){slot->cancelled=11;return;}
        memset(f,0,sizeof(*f));f->info=info;f->stack=s->alt;if(on)f->stack.flags|=1;
        f->mask[0]=s->suspending?s->saved:s->blocked;s->suspending=0;
        if(info.code==1&&!info.pid&&(n==11||n==4||n==5||n==7||n==8)){
            uint64_t address=(n==11||n==7)?threads[i].far:c->pc;
            f->fault=address;memcpy(&f->info.pid,&address,sizeof(address));
        }
        memcpy(f->regs,c->x,sizeof(c->x));f->sp=c->sp;f->pc=c->pc;f->pstate=c->pstate;
        f->magic=0x46508001;f->len=528;f->fpsr=(uint32_t)c->fpsr;f->fpcr=(uint32_t)c->fpcr;
        memcpy(f->q,c->q,sizeof(c->q));user_copy(slot->proc,sp,f,sizeof(*f),1);
        c->sp=sp;c->pc=a.handler;c->x[0]=(unsigned)n;c->x[1]=sp;c->x[2]=sp+128;c->x[30]=a.restorer;
        s->blocked|=a.mask;if(!(a.flags&0x40000000))s->blocked|=VX_BIT(n);s->blocked&=~VX_FIXED;
        if(a.flags&0x80000000)vx_set_action(i,(unsigned)n,(struct vx_action){0});
        return;
    }
}
static uint64_t vx_duration(uint64_t sec,uint64_t us){
    return sec*frequency+(us*frequency+999999)/1000000;
}
static int vx_unix(unsigned i,unsigned op,uint64_t a,uint64_t b,uint64_t d){
    unsigned p=sched.thread[i].proc;struct vx_signal *s=&vx[i];
    uint64_t mask=0;struct vx_terminal *term=&terminals[s->sid];
    if(op==VM_SIGACT){
        if(!a||a>64||(b&&(a==9||a==19)))return -22;
        struct vx_action act={0};
        if(b){if(user_check(p,b,sizeof(act),0))return -14;user_copy(p,b,&act,sizeof(act),0);act.mask&=~VX_FIXED;}
        if(d){if(user_check(p,d,sizeof(act),1))return -14;user_copy(p,d,&s->action[a],sizeof(act),1);}
        if(b){
            vx_set_action(i,(unsigned)a,act);
            if(act.handler==1||(!act.handler&&vx_default_ignore((unsigned)a)))
                vx_clear_process(p,VX_BIT(a));
        }
        return 0;
    }
    if(op==VM_SIGMASK){
        if(b){if(a>2)return -22;if(user_check(p,b,8,0))return -14;user_copy(p,b,&mask,8,0);}
        if(d){if(user_check(p,d,8,1))return -14;user_copy(p,d,&s->blocked,8,1);}
        if(b)s->blocked=(a==0?s->blocked|mask:a==1?s->blocked&~mask:mask)&~VX_FIXED;
        return 0;
    }
    if(op==VM_SIGPENDING){
        mask=vx_pending_bits(i)&s->blocked;if(user_check(p,a,8,1))return -14;user_copy(p,a,&mask,8,1);return 0;
    }
    if(op==VM_SIGSTACK){
        int on=vx_onstack(s,threads[i].ctx.c.sp);
        struct vx_stack st=s->alt;if(on)st.flags|=1;
        if(b&&user_check(p,b,sizeof(st),1))return -14;
        struct vx_stack in={0};
        if(a){
            if(on)return -1;
            if(user_check(p,a,sizeof(in),0))return -14;user_copy(p,a,&in,sizeof(in),0);
            in.flags=(uint32_t)in.flags;
            if(in.flags==2)in=(struct vx_stack){.flags=2};
            else if(in.flags)return -22;
            else if(in.size<6144||in.addr>=USER_VA_END||in.size>USER_VA_END-in.addr)return -12;
        }
        if(b)user_copy(p,b,&st,sizeof(st),1);if(a)s->alt=in;return 0;
    }
    if(op==VM_SIGPOLL){
        struct vx_poll req;
        if(b>VM_POLL_MAX)return -22;
        if(user_check(p,d,sizeof(req),0))return -14;
        user_copy(p,d,&req,sizeof(req),0);
        if(req.nsec>=1000000000||(req.sec!=UINT64_MAX&&req.sec>UINT32_MAX))return -22;
        if(b&&user_check(p,a,(unsigned)b*sizeof(struct vm_pollfd),1))return -14;
        s->deadline=req.sec==UINT64_MAX?UINT64_MAX:now()+vx_duration(req.sec,(req.nsec+999)/1000);
        s->saved=s->blocked;s->blocked=req.mask&~VX_FIXED;
        s->suspending=s->poll_active=1;return -4096;
    }
    if(op==VM_SIGSUSPEND||op==VM_SIGWAIT){
        if(user_check(p,a,8,0))return -14;user_copy(p,a,&mask,8,0);
        if(op==VM_SIGSUSPEND){s->saved=s->blocked;s->blocked=mask&~VX_FIXED;s->suspending=1;return -4096;}
        if(b&&user_check(p,b,sizeof(struct vx_info),1))return -14;
        s->deadline=UINT64_MAX;
        if(d){
            struct vm_time ts;if(user_check(p,d,sizeof(ts),0))return -14;user_copy(p,d,&ts,sizeof(ts),0);
            if(ts.nanoseconds>=1000000000||ts.seconds>UINT32_MAX)return -22;
            s->deadline=now()+vx_duration(ts.seconds,(ts.nanoseconds+999)/1000);
        }
        s->waiting=mask;s->wait_active=1;return -4096;
    }
    if(op==VM_ITIMER){
        if(a)return -95;unsigned leader=proc_leader(p);if(leader==VM_THREADS)return -3;s=&vx[leader];uint64_t t=now(),left=s->alarm>t?s->alarm-t:0;
        struct vx_interval old={s->interval/frequency,(s->interval%frequency)*1000000/frequency,left/frequency,(left%frequency)*1000000/frequency},in;
        if(d&&user_check(p,d,sizeof(old),1))return -14;
        if(b){
            if(user_check(p,b,sizeof(in),0))return -14;user_copy(p,b,&in,sizeof(in),0);
            if((uint64_t)in.at_s>UINT32_MAX||(uint64_t)in.period_s>UINT32_MAX||(uint64_t)in.at_us>=1000000||(uint64_t)in.period_us>=1000000)return -22;
            s->alarm=in.at_s||in.at_us?t+vx_duration(in.at_s,in.at_us):0;
            s->interval=vx_duration(in.period_s,in.period_us);
        }
        if(d)user_copy(p,d,&old,sizeof(old),1);return 0;
    }
    if(op==VM_GROUP)return vx_group(i,(unsigned)a,(int)b,(int)d);
    if(a>=VF_FDS||!fds[p].fd[a].node)return -9;
    unsigned node=fds[p].fd[a].node;
    int con=node<=VF_NODES&&vfs.node[node-1].type==VF_CON;
    struct sv_pty *pty=sv_pty_get(&services,node);
    if(!con&&!pty)return -25;
    if(op==VM_TTYGROUP){
        if(con){
            if(!term->foreground)return -25;
            if(b==0x540f||b==0x5429){
                unsigned result=b==0x540f?term->foreground:s->sid;
                if(user_check(p,d,4,1))return -14;user_copy(p,d,&result,4,1);return 0;
            }
            unsigned pg;if(user_check(p,d,4,0))return -14;user_copy(p,d,&pg,4,0);
            if(!vx_group_exists(s->sid,pg))return -1;
            if(s->pgid!=term->foreground&&!(s->blocked&VX_BIT(22))&&s->action[22].handler!=1){
                vx_send(i,0,22,0);return -4;
            }
            term->foreground=pg;term->active=1;return 0;
        }
        if(b==0x540f||b==0x5429){
            unsigned result=b==0x540f?pty->fg_pgid:pty->sid;
            if(user_check(p,d,4,1))return -14;user_copy(p,d,&result,4,1);return 0;
        }
        if(b>=0x5403&&b<=0x5404)return -25;
        if(b==0x5402)return -25;
        unsigned pg;if(user_check(p,d,4,0))return -14;user_copy(p,d,&pg,4,0);
        if(!pty->sid||s->sid!=pty->sid)return -25;
        if(!vx_group_exists(pty->sid,pg))return -1;
        pty->fg_pgid=pg;return 0;
    }
    if(op==VM_CONSOLE_ATTR){
        if(con){
            if(!term->foreground)return -25;
            if(user_check(p,d,sizeof(term->tty),b==0x5401))return -14;
            if(b==0x5401)user_copy(p,d,&term->tty,sizeof(term->tty),1);
            else if(b>=0x5402&&b<=0x5404){
                user_copy(p,d,&term->tty,sizeof(term->tty),0);
                if(b==0x5404)term->n=term->ready=term->eof=0;
            }else return -25;
            term->active=1;return 0;
        }
        if(pty){
            if(user_check(p,d,sizeof(pty->tty),b==0x5401))return -14;
            if(b==0x5401)user_copy(p,d,&pty->tty,sizeof(pty->tty),1);
            else if(b>=0x5402&&b<=0x5404){
                user_copy(p,d,&pty->tty,sizeof(pty->tty),0);
                sv_pty_sync_attr(pty);
                if(b==0x5404){pty->to[1].count=0;pty->ready=pty->eof=pty->edit_len=0;}
            }else return -25;
            return 0;
        }
        return -25;
    }
    if(!con)return -25;
    if(!(fds[p].fd[a].flags&VF_READ))return -9;
    if(!d)return 0;
    if(d>4096||user_check(p,b,(unsigned)d,1))return -14;
    if(term->foreground!=s->pgid){
        if(s->action[21].handler==1||(s->blocked&VX_BIT(21)))return -5;
        vx_send(i,0,21,0);return -4;
    }
    term->active=1;
    if(term->eof){term->eof=0;return 0;}
    if(!term->n||(!term->ready&&(term->tty.lflag&2)))return -11;
    unsigned k=term->n<d?term->n:(unsigned)d;
    user_copy(p,b,term->buf,k,1);term->n-=k;
    for(unsigned j=0;j<term->n;j++)term->buf[j]=term->buf[j+k];
    if(!term->n)term->ready=0;
    return (int)k;
}
static void vx_terminal_input(unsigned sid){
    struct vx_terminal *t=&terminals[sid];if(!t->active)return;
    for(unsigned x=0;x<64;x++){
        if(t->ready||t->eof||t->n>=sizeof(t->buf))break;
        int input=console_input_byte();
        if(input<0)break;
        unsigned char ch=(unsigned char)input;
        if(ch=='\r'&&(t->tty.iflag&256))ch='\n';
        if((t->tty.lflag&1)&&ch){
            unsigned sig=ch==t->tty.cc[0]?2:ch==t->tty.cc[1]?3:ch==t->tty.cc[10]?20:0;
            if(sig){
                for(unsigned j=CHILD_FIRST;j<VM_THREADS;j++)if(vx_is_task(j)&&vx[j].sid==sid&&vx[j].pgid==t->foreground)vx_process_queue(sched.thread[j].proc,sig,0,128,0);
                t->n=0;continue;
            }
        }
        if(t->tty.lflag&2){
            if(ch==t->tty.cc[2]||ch==8){if(t->n){t->n--;if(t->tty.lflag&8)puts("\b \b");}continue;}
            if(ch==t->tty.cc[3]){t->n=0;continue;}
            if(ch==t->tty.cc[4]){if(t->n)t->ready=1;else t->eof=1;continue;}
            if(ch=='\n'||t->n+1==sizeof(t->buf))t->ready=1;
        }
        if(t->tty.lflag&8){if(ch=='\n')putc('\r');putc((char)ch);}
        t->buf[t->n++]=ch;
    }
}
static void vx_wake(unsigned i){
    struct vx_signal *s=&vx[i];struct vm_slot *slot=&sched.thread[i];
    if(!vx_is_live(i))return;
    unsigned leader=proc_leader(slot->proc);
    if(leader<VM_THREADS&&vx[leader].alarm&&now()>=vx[leader].alarm){
        struct vx_signal *timer=&vx[leader];timer->alarm=timer->interval?now()+timer->interval:0;
        vx_process_queue(slot->proc,14,0,128,0);
    }
    if(!is_posix_worker(i)&&s->sid==vx_pid(i))vx_terminal_input(s->sid);
    uint64_t *x=threads[i].ctx.c.x;
    if(slot->state==SIGNAL_WAIT&&s->wait_active){
        struct vx_info info;int n=vx_take_for(i,s->waiting,&info);
        if(n||now()>=s->deadline){
            if(n&&x[1])user_copy(slot->proc,x[1],&info,sizeof(info),1);
            s->wait_active=0;x[0]=(uint64_t)(n?n:-11);enqueue(i);return;
        }
    }
    uint64_t pending=vx_pending_bits(i)&~s->blocked;
    while(pending){
        unsigned n=(unsigned)__builtin_ctzll(pending)+1;
        struct vx_action a=s->action[n];
        if(a.handler==1||(!a.handler&&vx_default_ignore(n))){vx_clear(&s->pending,VX_BIT(n));pending&=~VX_BIT(n);continue;}
        if(slot->state==NANO_SLEEP||slot->state==JOIN_WAIT||slot->state==PIPE_WAIT||slot->state==SIGNAL_WAIT||slot->state==FUTEX_WAIT){
            if(!(s->pending.bits&VX_BIT(n))){
                struct vx_pending *q=&vx_process_pending[slot->proc];struct vx_info info={0};
                for(unsigned j=0;j<q->count;j++)if(q->queue[j].signo==(int)n){info=q->queue[j];break;}
                if(!info.signo||s->pending.count==VX_Q||(n>=32&&s->pending.count>=VX_Q-31))break;
                if(vx_take(q,VX_BIT(n),&info)!=(int)n)break;
                s->pending.queue[s->pending.count++]=info;s->pending.bits|=VX_BIT(n);
            }
            if(slot->state==NANO_SLEEP)drop_timer(i);
            if(slot->state==FUTEX_WAIT)task_futex_remove(i);
            if((slot->state==JOIN_WAIT||slot->state==PIPE_WAIT)&&
               (n!=32&&n!=33)&&((a.flags&0x10000000)||(!a.handler&&(VX_STOP&VX_BIT(n)))))threads[i].ctx.c.pc-=4;
            else x[0]=(uint64_t)-4;
            s->wait_active=s->poll_active=0;
            if(!a.handler&&s->suspending){s->blocked=s->saved;s->suspending=0;}
            enqueue(i);
        }
        break;
    }
    if(slot->state==SIGNAL_WAIT&&s->poll_active){
        int64_t result=posix_poll(i,x[0],x[1]);
        if(result||now()>=s->deadline){
            s->blocked=s->saved;s->suspending=s->poll_active=0;
            x[0]=(uint64_t)result;enqueue(i);
        }
    }
}
