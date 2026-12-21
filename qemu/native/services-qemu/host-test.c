#include "sched.h"
#include "vm_pages.h"
#include "lifecycle.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <sched.h>
static struct vm_sched s;
#define HOST_FRAMES 96u
static struct vp_pool pool;
static uint16_t refs[HOST_FRAMES];
static unsigned count[VM_THREADS], simultaneous[VM_THREADS], ready, go, claimed;
static void invariant(void){
    uint64_t all=0;unsigned owners=0;
    for(unsigned c=0;c<VM_CPUS;c++){
        assert(!(all&s.runq[c]));all|=s.runq[c];
        if(s.current[c]>=0){owners++;assert(s.thread[s.current[c]].owner==(int)c);}
    }
    for(unsigned i=0;i<VM_THREADS;i++){
        struct vm_slot *t=&s.thread[i];assert(!!(all&(UINT64_C(1)<<i))==(t->state==READY));
        if(t->state==READY){assert(t->queued>=0&&t->owner==-1);assert(s.runq[t->queued]&(UINT64_C(1)<<i));}
        if(t->state==RUNNING){assert(t->owner>=0&&t->queued==-1&&s.current[t->owner]==(int)i);}
    }
    assert(owners==s.active);
}
static void *cpu_thread(void *arg){
    unsigned cpu=(unsigned)(uintptr_t)arg;
    __atomic_fetch_add(&ready,1,__ATOMIC_RELEASE);
    while(!__atomic_load_n(&go,__ATOMIC_ACQUIRE))sched_yield();
    for(unsigned n=0;n<20000;n++){
        vm_lock(&s);unsigned f=vp_alloc(&pool);assert(f&&pool.refs[f-1]==1);assert(!vp_ref(&pool,f));int i=vm_claim(&s,cpu);assert(i>=0);invariant();vm_unlock(&s);
        assert(__atomic_fetch_add(&simultaneous[i],1,__ATOMIC_ACQ_REL)==0);
        if(n==0){__atomic_fetch_add(&claimed,1,__ATOMIC_ACQ_REL);while(__atomic_load_n(&claimed,__ATOMIC_ACQUIRE)!=VM_CPUS)sched_yield();}
        if((n&127)==0)sched_yield();
        assert(__atomic_fetch_sub(&simultaneous[i],1,__ATOMIC_ACQ_REL)==1);
        vm_lock(&s);assert(!vp_put(&pool,f)&&!vp_put(&pool,f));count[i]++;assert(!vm_release(&s,cpu,(unsigned)i,READY));invariant();vm_unlock(&s);
    }
    return NULL;
}
int main(void){
    struct vm_waitq queue={0};
    assert(vm_wait_pop(&queue)==-1 && vm_wait_add(&queue,VM_THREADS)==-1);
    for(unsigned n=0;n<VM_THREADS;n++)assert(!vm_wait_add(&queue,n));
    assert(vm_wait_add(&queue,0)==-1);
    for(unsigned n=0;n<VM_THREADS*3;n++){
        assert(vm_wait_pop(&queue)==(int)(n%VM_THREADS));
        assert(!vm_wait_add(&queue,n%VM_THREADS));
    }
    for(unsigned n=0;n<VM_THREADS;n++)assert(vm_wait_pop(&queue)==(int)n);
    assert(!queue.present && vm_wait_pop(&queue)==-1);
    struct life_slot l[VM_THREADS]={0};
    assert(!life_open(&l[24],20,1));uint64_t old=life_handle(&l[24],24);
    assert(life_decode(l,24,VM_THREADS,old,20,1)==24);
    assert(life_decode(l,24,VM_THREADS,old,21,1)==-1);
    assert(life_decode(l,24,VM_THREADS,old,20,2)==-1);
    assert(life_open(&l[24],20,1)==-1);life_close(&l[24]);
    assert(!life_open(&l[24],20,1));assert(old!=life_handle(&l[24],24));
    assert(life_decode(l,24,VM_THREADS,old,20,1)==-1);life_close(&l[24]);
    l[24].generation=UINT32_MAX;assert(life_open(&l[24],20,1)==-1);
    unsigned first,n;assert(!vp_range(VP_BASE,VP_SIZE,&first,&n)&&first==0&&n==1);
    assert(!vp_range(VP_BASE, (uint64_t)VP_LEGACY_SLOTS*VP_SIZE, &first, &n)&&first==0&&n==VP_LEGACY_SLOTS);
#if VM_GC_PAGES
    assert(!vp_range(VM_GC_BASE,VM_GC_END-VM_GC_BASE,&first,&n));
    assert(first==VP_NORMAL_SLOTS&&n==VM_GC_PAGES);
    assert(vp_va(first)==VM_GC_BASE&&vp_va(first+n-1)==VM_GC_END-VP_SIZE);
    assert(vp_range(VM_GC_BASE-VP_SIZE,VP_SIZE,&first,&n)==-22);
    assert(vp_range(VM_GC_END-VP_SIZE,2*VP_SIZE,&first,&n)==-22);
    assert(vp_range(VM_GC_END,VP_SIZE,&first,&n)==-22);
#endif
    assert(!vp_range(VM_ANON_EXT_BASE,(uint64_t)VM_ANON_EXT_PAGES*VP_SIZE,&first,&n)&&first==VP_LEGACY_SLOTS&&n==VM_ANON_EXT_PAGES);
    assert(vp_range(VP_BASE, (uint64_t)(VP_SLOTS+1)*VP_SIZE, &first, &n)==-22);
    assert(vp_range(VP_BASE-1,VP_SIZE,&first,&n));assert(vp_range(VP_BASE,UINT64_MAX,&first,&n));assert(vp_range(VP_BASE+VP_SIZE*(VP_LEGACY_SLOTS-1),2*VP_SIZE,&first,&n));assert(vp_range(VP_BASE+1,VP_SIZE,&first,&n));assert(!vp_perm(7)&&vp_perm(6));
    vp_init(&pool, refs, HOST_FRAMES, 0x40000000);
    for(unsigned j=1;j<=HOST_FRAMES;j++)assert(vp_alloc(&pool)==j);
    assert(!vp_alloc(&pool)&&pool.used==HOST_FRAMES);assert(!vp_ref(&pool,1)&&!vp_put(&pool,1)&&pool.used==HOST_FRAMES);
    for(unsigned j=1;j<=HOST_FRAMES;j++){assert(!vp_put(&pool,j));}assert(!pool.used&&vp_put(&pool,1)==-1);
    vm_init(&s);s.thread[0].affinity=1;assert(!vm_ready(&s,0));assert(vm_ready(&s,0)==-1);
    assert(vm_claim(&s,1)==-1);assert(vm_claim(&s,0)==0);assert(vm_release(&s,1,0,READY)==-1);
    s.thread[0].affinity=2;assert(!vm_release(&s,0,0,READY));assert(vm_claim(&s,1)==0);assert(s.thread[0].migrations==1);assert(!vm_release(&s,1,0,DONE));
    vm_init(&s);assert(!vm_ready(&s,0));
    assert(!vm_suspend(&s,0)&&s.thread[0].state==SUSPENDED&&vm_claim(&s,0)==-1);
    assert(!vm_resume(&s,0)&&vm_claim(&s,0)==0);
    assert(!vm_suspend(&s,0)&&!vm_release(&s,0,0,SLEEP));
    assert(!vm_ready(&s,0)&&vm_claim(&s,0)==-1);
    assert(!vm_resume(&s,0)&&vm_claim(&s,0)==0&&!vm_release(&s,0,0,DONE));
    vm_init(&s);s.thread[0].proc=0;s.thread[1].proc=1;s.thread[2].proc=1;s.proc[0].rights[0]=VM_SEND;s.proc[1].rights[0]=VM_RECV;
    struct vm_msg m;assert(vm_send(&s,1,1,1)==-13);assert(vm_recv(&s,0,1,&m)==-13);assert(vm_send(&s,0,2,1)==-13);assert(vm_recv(&s,1,1,&m)==-11);
    for(unsigned n=0;n<VM_QUEUE;n++)assert(!vm_send(&s,0,1,n));
    assert(vm_send(&s,0,1,0)==-11);
    for(unsigned n=0;n<VM_QUEUE;n++)assert(!vm_recv(&s,n&1?1:2,1,&m)&&m.from==1&&m.value==n);
    struct vm_sync obj={.owner=-1};assert(!vm_mutex_take(&obj,0));assert(vm_mutex_take(&obj,0)==-35);assert(vm_mutex_take(&obj,1)==-11);assert(vm_mutex_drop(&obj,1)==-13);assert(!vm_mutex_drop(&obj,0));assert(!vm_mutex_take(&obj,1));assert(vm_sem_take(&obj)==-11);obj.sem++;assert(!vm_sem_take(&obj));
    vm_init(&s);s.thread[0].priority=0;s.thread[1].priority=3;s.thread[0].affinity=s.thread[1].affinity=1;assert(!vm_ready(&s,0));assert(!vm_ready(&s,1));assert(vm_claim(&s,0)==1);assert(!vm_release(&s,0,1,READY));
    unsigned low=0;for(unsigned n=0;n<32;n++){int i=vm_claim(&s,0);assert(i>=0);low+=(i==0);assert(!vm_release(&s,0,(unsigned)i,READY));}assert(low);
    vm_init(&s);assert(!vm_ready(&s,0));assert(vm_claim(&s,3)==0&&s.steals==1);assert(!vm_release(&s,3,0,DONE));
    vm_init(&s);for(unsigned i=0;i<VM_THREADS;i++)assert(!vm_ready(&s,i));
    pthread_t th[VM_CPUS];for(unsigned c=0;c<VM_CPUS;c++)assert(!pthread_create(&th[c],NULL,cpu_thread,(void *)(uintptr_t)c));
    while(__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=VM_CPUS)sched_yield();
    __atomic_store_n(&go,1,__ATOMIC_RELEASE);
    for(unsigned c=0;c<VM_CPUS;c++)assert(!pthread_join(th[c],NULL));
    unsigned total=0;for(unsigned i=0;i<VM_THREADS;i++){assert(count[i]&&s.thread[i].state==READY&&s.thread[i].owner==-1);total+=count[i];}
    assert(!pool.used&&pool.allocs==80000+HOST_FRAMES);
    assert(total==80000&&s.cpu_mask==15&&s.active==0&&s.peak==4);printf("PASS: %u dispatches, peak %u, steals %u; queue invariants, priority aging, port rights, mutex/semaphore; page pool exhaustion/refcounts, 80000 concurrent allocations\n",total,s.peak,s.steals);
}
