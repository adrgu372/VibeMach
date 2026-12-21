/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "posix-fd.h"
#include "spawn-plan.h"
#include "futex-key.h"
#include "file-map.h"
static struct pf_state fd;
static struct sv_state sv;
static struct vf_table t[2];
int main(void){
    int e=sv_notify_new(&sv,&t[0],ND_EVENT,2,1);assert(e>=0);
    struct nd_object *o=sv_notify_get(&sv,t[0].fd[e].node);uint64_t value=0;
    assert(nd_poll(o,0)==(VM_POLLIN|VM_POLLOUT));
    assert(nd_read(o,0,&value)==8&&value==1&&o->count==1);
    assert(nd_read(o,0,&value)==8&&value==1&&!o->count&&nd_read(o,0,&value)==-11);
    assert(nd_write(o,ND_MAX_COUNT)==8&&nd_poll(o,0)==VM_POLLIN);
    assert(nd_write(o,1)==-11&&nd_write(o,UINT64_MAX)==-22);
    assert(pf_dup(&fd,&sv,&t[0],&t[0],0,0,e,96,1)==96&&o->refs==2);
    assert(pf_fcntl(&fd,&sv,&t[0],0,96,VM_F_GETFD,0)==1);
    pf_close(&fd,&sv,&t[0],0,e);assert(o->refs==1);
    pf_close(&fd,&sv,&t[0],0,96);assert(!o->refs);
    e=sv_notify_new(&sv,&t[0],ND_TIMER,0,0);assert(e>=0);
    o=sv_notify_get(&sv,t[0].fd[e].node);
    struct vm_timer_spec spec={0,10,0,20},old;
    assert(!nd_set(o,100,0,&spec,&old)&&!old.value_sec&&!old.value_ns);
    assert(!nd_poll(o,119)&&nd_poll(o,120)==VM_POLLIN);
    assert(nd_read(o,149,&value)==8&&value==3&&o->next==150);
    nd_get(o,149,&old);assert(old.value_ns==1&&old.interval_ns==10);
    spec.value_ns=1;spec.interval_ns=0;assert(!nd_set(o,200,VM_TIMER_ABSTIME,&spec,0));
    assert(nd_read(o,200,&value)==8&&value==1&&!o->armed);
    spec.value_ns=ND_NS;assert(nd_set(o,0,0,&spec,0)==-22);
    assert(nd_write(o,1)==-22);
    pf_close_all(&fd,&sv,&t[0],0);
    /* Named abstract listener, independent client aliases, pending rights lifetime. */
    struct vm_local_addr addr={.length=5,.name={0,'v',0,'b','e'}};
    int l=sv_local_new(&sv,&t[0]),c=sv_local_new(&sv,&t[1]),d=sv_local_new(&sv,&t[1]);
    assert(l>=0&&c>=0&&d>=0);
    unsigned lid=(t[0].fd[l].node-SV_SOCKET_BASE)/2,cid=(t[1].fd[c].node-SV_SOCKET_BASE)/2,did=(t[1].fd[d].node-SV_SOCKET_BASE)/2;
    struct sl_pair *server=&sv.sockets[lid],*client=&sv.sockets[cid];
    assert(sl_read(client,0,(uint8_t*)&value,1,0)==-107);
    assert(!sl_bind(sv.sockets,lid,&addr)&&sl_bind(sv.sockets,did,&addr)==-98);
    assert(!sl_listen(server,1)&&!sl_connect(sv.sockets,cid,&addr));
    assert(sl_connect(sv.sockets,did,&addr)==-11&&(sl_poll(server,0)&VM_POLLIN));
    unsigned sent=(unsigned)sv_notify_new(&sv,&t[1],ND_EVENT,7,0);assert(sent<VF_FDS);
    struct nd_object *ev=sv_notify_get(&sv,t[1].fd[sent].node);
    int32_t right=(int32_t)sent;
    uint8_t bytes[8]={4};
    assert(pf_send_rights(&fd,&sv,&t[1],1,t[1].fd[c].node,bytes,1,&right,1)==1&&ev->refs==2);
    pf_close(&fd,&sv,&t[1],1,sent);
    struct vm_local_addr peer;int a=sv_local_accept(&sv,&t[0],t[0].fd[l].node,&peer);
    assert(a>=0&&!peer.length&&!server->pending);
    unsigned count=1,flags=0;right=-1;
    assert(pf_recv_rights(&fd,&sv,&t[0],0,t[0].fd[a].node,bytes,1,0,1,&right,&count,1,&flags)==1&&count==1&&!flags);
    assert(nd_read(sv_notify_get(&sv,t[0].fd[right].node),0,&value)==8&&value==7);
    pf_close(&fd,&sv,&t[0],0,(unsigned)right);
    assert(!sl_connect(sv.sockets,did,&addr)&&server->pending==1);
    sent=(unsigned)sv_notify_new(&sv,&t[1],ND_EVENT,1,0);ev=sv_notify_get(&sv,t[1].fd[sent].node);
    right=(int32_t)sent;assert(pf_send_rights(&fd,&sv,&t[1],1,t[1].fd[d].node,bytes,1,&right,1)==1);
    pf_close(&fd,&sv,&t[1],1,sent);assert(ev->refs==1);
    pf_close(&fd,&sv,&t[0],0,l);assert(!ev->refs&&!server->refs[0]&&!sv.sockets[did].refs[1]);
    assert(sl_find(sv.sockets,&addr)<0);
    pf_close_all(&fd,&sv,&t[0],0);pf_close_all(&fd,&sv,&t[1],1);
    for(unsigned j=0;j<SL_PAIRS;j++)assert(!sv.sockets[j].refs[0]&&!sv.sockets[j].refs[1]);
    for(unsigned j=0;j<PF_COUNT;j++)assert(!fd.ofd[j].refs);
    /* Frame rather than VA identifies shared futex. Pin prohibits reuse
       even when the last descriptor and mapping are already gone. */
    struct vp_pool pool;uint16_t refs[4];vp_init(&pool,refs,4,0);
    unsigned frame=vp_alloc(&pool);assert(frame==1);
    struct vp_slot shared={.frame=frame,.shared=1,.perm=VP_R|VP_W};
    struct vm_futex_key key,other,wrong;
    assert(!futex_key(1,0x82000008,1,&shared,&key));
    assert(!futex_key(2,0x85000008,1,&shared,&other));
    assert(key.process==other.process&&key.address==other.address);
    assert(!futex_key(2,0x85000008,0,&shared,&wrong)&&wrong.process!=key.process);
    struct vm_futex_queue q={0};unsigned pins[VM_THREADS]={0};
    assert(!futex_wait_pin(&q,&pool,pins,1,key)&&refs[0]==2);
    assert(!vp_put(&pool,frame)&&refs[0]==1&&vp_alloc(&pool)==2);
    assert(futex_pop(&q,wrong.process,wrong.address)==-1);
    assert(futex_pop(&q,other.process,other.address)==1);
    assert(!futex_wait_remove(&q,&pool,pins,1)&&refs[0]==0&&vp_alloc(&pool)==1);
    assert(!vp_put(&pool,1)&&!vp_put(&pool,2)&&!pool.used);
    struct vm_mem_map request={8192,4096,VP_R};
    assert(!file_map_range(8193,&request));
    request.length=12288;assert(file_map_range(8193,&request)==-22);
    request.length=4096;request.offset=1;assert(file_map_range(8193,&request)==-22);
    /* Condvar broadcast: one older waiter already woke; migrate the next
       from its barrier to the mutex. A third process cannot be affected. */
    struct vm_futex_queue rq={0};
    assert(!futex_add(&rq,1,1,0x1000));
    assert(!futex_add(&rq,2,1,0x1000));
    assert(!futex_add(&rq,3,2,0x1000));
    assert(!futex_add(&rq,4,1,0x1000));
    assert(!futex_add(&rq,5,1,0x2000));
    assert(futex_pop(&rq,1,0x1000)==1);
    uint32_t mask=rq.mask;
    assert(futex_requeue_private(&rq,1,0x1000,0x2000,1)==1&&rq.mask==mask);
    assert(futex_pop(&rq,1,0x1000)==4);
    assert(futex_pop(&rq,2,0x1000)==3);
    assert(futex_pop(&rq,1,0x2000)==2);
    assert(futex_pop(&rq,1,0x2000)==5&&!rq.mask);
    assert(!futex_requeue_private(&rq,1,0x1000,0x1000,1));
    puts("[HOST FUTEX] PASS private requeue, bounded move, FIFO, process isolation and wait membership");
    /* Explicit spawn captures references, not all descriptors. Multiple
       child mappings may share an OFD. Invalid plans leave no holds. */
    {struct vm_spawn_plan plan={0};
    int a=sv_notify_new(&sv,&t[0],ND_EVENT,7,0);
    int b=sv_notify_new(&sv,&t[0],ND_EVENT,3,0);
    assert(a>=0&&b>=0&&a!=b);
    struct nd_object *shared_event=sv_notify_get(&sv,t[0].fd[a].node);
    assert(pf_fcntl(&fd,&sv,&t[0],0,a,VM_F_SETFD,1)==0);
    struct vm_spawn_fds req={.count=2,.flags=VM_SPAWN_DIE_WITH_PARENT,.map={{a,7},{a,8}}};
    req.map[1].destination=7;
    assert(spawn_plan_capture(&plan,&fd,&sv,&t[0],0,&req)==-22&&!plan.count&&shared_event->refs==1);
    req.map[1].destination=8;
    assert(!spawn_plan_capture(&plan,&fd,&sv,&t[0],0,&req)&&plan.count==2&&shared_event->refs==3);
    spawn_plan_drop(&plan,&fd,&sv);assert(!plan.count&&shared_event->refs==1);
    assert(!spawn_plan_capture(&plan,&fd,&sv,&t[0],0,&req));
    pf_close_all(&fd,&sv,&t[0],0);assert(shared_event->refs==2);
    spawn_plan_install(&plan,&fd,&t[1],1);
    assert(!plan.count&&t[1].fd[7].node&&t[1].fd[8].node&&!t[1].fd[0].node&&!t[1].fd[1].node);
    assert(pf_fcntl(&fd,&sv,&t[1],1,7,VM_F_GETFD,0)==0);
    assert(pf_get(&fd,&t[1],1,7)==pf_get(&fd,&t[1],1,8));
    pf_close_all(&fd,&sv,&t[1],1);assert(!shared_event->refs);
    puts("[HOST SPAWN] PASS explicit aliases, CLOEXEC override, duplicate target refusal, rollback, lifetime and noninheritance");}
    puts("[HOST RUNTIME] PASS event/timer counts, high FD, abstract bind/listen/connect/accept, backlog, SCM cleanup, shared futex pin and private file range");
    return 0;
}
