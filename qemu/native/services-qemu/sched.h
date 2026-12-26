#ifndef VM_SMP_SCHED_H
#define VM_SMP_SCHED_H
#include <stdint.h>
#define VM_CPUS 4u
#ifdef VM_TARGET_PI
#define VM_THREADS 32u
#define VM_PROCS 31u
#else
#define VM_THREADS 48u
#define VM_PROCS 39u
#endif
_Static_assert(VM_THREADS<=64 && VM_PROCS<=64,"scheduler mask capacity");
#define VM_ALL 15u
#define VM_QUEUE 8u
#define VM_PORTS 2u
#define VM_SEND 1u
#define VM_RECV 2u
enum vm_state { FREE, READY, RUNNING, WAIT, SLEEP, DONE, FAULT, MUTEX_WAIT, SEM_WAIT, JOIN_WAIT, PIPE_WAIT, PORT_WAIT, IO_WAIT, NANO_SLEEP, SUSPENDED, CHILD_EVENT_WAIT, FUTEX_WAIT, SIGNAL_WAIT };
struct vm_msg { uint64_t from,value; };
struct vm_port { unsigned head,count; struct vm_msg queue[VM_QUEUE]; };
struct vm_proc { unsigned threads; uint8_t rights[VM_PORTS]; };
struct vm_slot {
    enum vm_state state;
    int owner,last,status,queued;
    unsigned proc,affinity,mask,dispatch,irq,migrations,priority,wait_port,cancelled,suspended,child_event,inherited;
    uint64_t deadline,stamp;
};
struct vm_sched {
#ifndef VM_TARGET_PI
    unsigned next_ticket;
#endif
    unsigned lock,active,peak,cpu_mask,steals,present;
    uint64_t clock;
    int current[VM_CPUS];
    uint64_t runq[VM_CPUS];
    struct vm_slot thread[VM_THREADS];
    struct vm_proc proc[VM_PROCS];
    struct vm_port port[VM_PORTS];
};
#ifdef VM_TARGET_PI
static inline void vm_lock(struct vm_sched *s) {
    while(__atomic_exchange_n(&s->lock,1,__ATOMIC_ACQUIRE))
        while(__atomic_load_n(&s->lock,__ATOMIC_RELAXED)){
#if defined(__aarch64__)
            __asm__ volatile("yield");
#endif
        }
}
static inline void vm_unlock(struct vm_sched *s){__atomic_store_n(&s->lock,0,__ATOMIC_RELEASE);}
#else
/* Each vCPU waits for its own ticket. A polling core cannot repeatedly
 * overtake the owner of the next runnable task. Both counters wrap. */
static inline void vm_lock(struct vm_sched *s) {
    unsigned ticket=__atomic_fetch_add(&s->next_ticket,1u,__ATOMIC_RELAXED);
    while(__atomic_load_n(&s->lock,__ATOMIC_ACQUIRE)!=ticket){
#if defined(__aarch64__)
        __asm__ volatile("yield");
#endif
    }
}
static inline void vm_unlock(struct vm_sched *s){
    unsigned ticket=__atomic_load_n(&s->lock,__ATOMIC_RELAXED);
    __atomic_store_n(&s->lock,ticket+1u,__ATOMIC_RELEASE);
}
#endif
/* The scheduler lock protects thread ownership, all run queues and IPC. */
static inline void vm_init(struct vm_sched *s){
    *s=(struct vm_sched){.present=VM_ALL};
    for(unsigned c=0;c<VM_CPUS;c++)s->current[c]=-1;
    for(unsigned i=0;i<VM_THREADS;i++)s->thread[i]=(struct vm_slot){.owner=-1,.last=-1,.queued=-1,.affinity=VM_ALL,.priority=1};
}
static inline unsigned vm_load(uint64_t q){unsigned n=0;while(q){q&=q-1;n++;}return n;}
static inline int vm_ready(struct vm_sched *s,unsigned i){
    if(i>=VM_THREADS)return -1;
    struct vm_slot *t=&s->thread[i];
    if(t->owner!=-1||t->queued!=-1||!(t->affinity&s->present)||t->affinity&~VM_ALL)return -1;
    if (t->suspended) { t->state = SUSPENDED; return 0; }
    unsigned best=VM_CPUS,load=VM_THREADS+2;
    for(unsigned c=0;c<VM_CPUS;c++)if((t->affinity&s->present)&(1u<<c)){
        unsigned n=vm_load(s->runq[c])+(s->current[c]!=-1);
        if(n<load||(n==load&&(int)c==t->last)){best=c;load=n;}
    }
    t->queued=(int)best;t->state=READY;t->stamp=s->clock;s->runq[best]|=UINT64_C(1)<<i;return 0;
}
static inline int vm_claim(struct vm_sched *s,unsigned cpu){
    if(cpu>=VM_CPUS||!(s->present&(1u<<cpu))||s->current[cpu]!=-1)return -1;
    int best=-1;uint64_t score=0;
    /* Locality preference is small; age eventually beats base priority. */
    for(unsigned q=0;q<VM_CPUS;q++)for(uint64_t ready=s->runq[q];ready;ready&=ready-1){
        unsigned i=(unsigned)__builtin_ctzll(ready);
        if(i>=VM_THREADS)continue;
        struct vm_slot *t=&s->thread[i];if(t->state!=READY||t->queued!=(int)q||t->owner!=-1||!(t->affinity&(1u<<cpu)))continue;
        unsigned priority=t->inherited>t->priority?t->inherited:t->priority;
        uint64_t p=s->clock-t->stamp+4*priority+(q==cpu?2:0);
        if(best<0||p>score){best=(int)i;score=p;}
    }
    if(best<0)return -1;
    struct vm_slot *t=&s->thread[best];
    if(t->queued!=(int)cpu)s->steals++;
    s->runq[t->queued]&=~(UINT64_C(1)<<best);t->queued=-1;
    t->state=RUNNING;t->owner=(int)cpu;s->current[cpu]=best;
    if(t->last>=0&&t->last!=(int)cpu)t->migrations++;
    t->last=(int)cpu;t->mask|=1u<<cpu;t->dispatch++;s->clock++;s->cpu_mask|=1u<<cpu;
    if(++s->active>s->peak)s->peak=s->active;
    return best;
}
static inline int vm_release(struct vm_sched *s,unsigned cpu,unsigned i,enum vm_state state){
    if(cpu>=VM_CPUS||i>=VM_THREADS||s->current[cpu]!=(int)i||s->thread[i].owner!=(int)cpu||s->thread[i].state!=RUNNING||state==RUNNING||state==FREE)return -1;
    struct vm_slot *t=&s->thread[i];t->owner=-1;t->state=state;s->current[cpu]=-1;s->active--;
    return state==READY?vm_ready(s,i):0;
}
static inline int vm_suspend(struct vm_sched *s, unsigned id) {
    if (id >= VM_THREADS) return -1;
    struct vm_slot *slot = &s->thread[id];
    if (slot->state == FREE || slot->state == DONE || slot->state == FAULT) return -1;
    if (slot->state == READY) {
        if (slot->queued < 0 || slot->owner != -1) return -1;
        s->runq[slot->queued] &= ~(UINT64_C(1) << id);
        slot->queued = -1;
        slot->state = SUSPENDED;
    }
    slot->suspended = 1;
    return 0;
}

static inline int vm_resume(struct vm_sched *s, unsigned id) {
    if (id >= VM_THREADS) return -1;
    struct vm_slot *slot = &s->thread[id];
    if (slot->state == FREE || slot->state == DONE || slot->state == FAULT) return -1;
    slot->suspended = 0;
    return slot->state == SUSPENDED ? vm_ready(s, id) : 0;
}

static inline int vm_send(struct vm_sched *s,unsigned from,unsigned port,uint64_t value){
    if(from>=VM_THREADS||!port||port>VM_PORTS)return -22;
    unsigned p=s->thread[from].proc; if(p>=VM_PROCS||!(s->proc[p].rights[port-1]&VM_SEND))return -13;
    struct vm_port *q=&s->port[port-1];if(q->count==VM_QUEUE)return -11;
    q->queue[(q->head+q->count)%VM_QUEUE]=(struct vm_msg){p+1,value};q->count++;return 0;
}
static inline int vm_recv(struct vm_sched *s,unsigned i,unsigned port,struct vm_msg *m){
    if(i>=VM_THREADS||!port||port>VM_PORTS)return -22;
    unsigned p=s->thread[i].proc;if(p>=VM_PROCS||!(s->proc[p].rights[port-1]&VM_RECV))return -13;
    struct vm_port *q=&s->port[port-1];if(!q->count)return -11;
    *m=q->queue[q->head];q->head=(q->head+1)%VM_QUEUE;q->count--;return 0;
}
/* Bounded FIFO of scheduler slots. The scheduler lock protects membership. */
struct vm_waitq {
    uint64_t present;
    unsigned head, count;
    uint8_t entries[VM_THREADS];
};

static inline int vm_wait_add(struct vm_waitq *q, unsigned thread) {
    if (thread >= VM_THREADS || q->count == VM_THREADS ||
        (q->present & (UINT64_C(1) << thread))) return -1;
    q->entries[(q->head + q->count) % VM_THREADS] = (uint8_t)thread;
    q->present |= UINT64_C(1) << thread;
    q->count++;
    return 0;
}

static inline int vm_wait_pop(struct vm_waitq *q) {
    if (!q->count) return -1;
    unsigned thread = q->entries[q->head];
    q->head = (q->head + 1) % VM_THREADS;
    q->count--;
    q->present &= ~(UINT64_C(1) << thread);
    return (int)thread;
}
/* One lab mutex and counting semaphore, scoped to a single task. */
struct vm_sync { int owner; unsigned sem; };
static inline int vm_mutex_take(struct vm_sync *m,unsigned i){if(m->owner==(int)i)return -35;if(m->owner>=0)return -11;m->owner=(int)i;return 0;}
static inline int vm_mutex_drop(struct vm_sync *m,unsigned i){if(m->owner!=(int)i)return -13;m->owner=-1;return 0;}
static inline int vm_sem_take(struct vm_sync *m){if(!m->sem)return -11;m->sem--;return 0;}
#endif
