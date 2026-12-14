/* Native SMP QEMU-only bring-up. Reuses Native 0.2 ELF validator and trap ABI.
 * QEMU-only VFS and userspace; no Pi devices. */
#include <stdint.h>
#include <stddef.h>
#include "sched.h"
#include "vm_pages.h"
#include "lifecycle.h"
#include "vfs.h"
#include "services.h"
#include "storage.h"
#include "virtio.h"
#include "virtio-rng.h"
#include "virtio-net.h"
#include "virtio-gpu.h"
#include "virtio-input.h"
#include "launch.h"
#include "qemu-platform.h"
#include "vm_clock.h"
#include "zone.h"
#include "futex.h"
#include "mutex_sched.h"
#include "abi/futex_calls.h"
#include "abi/port_calls.h"
#include "abi/task_control.h"
#include "range-write.h"
#include "native_elf.h"
#define ALIGNED __attribute__((aligned(4096)))
#define UXN (1ULL<<54)
#define PXN (1ULL<<53)
#define USER (1ULL<<6)
#define RO (1ULL<<7)
#define NG (1ULL<<11)
#define GICD 0x08000000UL
#define GICC 0x08010000UL
static uintptr_t rtc_mmio;
static uintptr_t uart_mmio = QEMU_UART_BASE;
#define UART uart_mmio
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define TEST_THREADS 20u
#define TEST_PROCS 19u
#define PARENTS 4u
#define CHILD_FIRST (TEST_THREADS+PARENTS)
#define PROC_FIRST (TEST_PROCS+PARENTS)
#define ROUNDS 8u
#define WORKERS 8u
#define RECEIVER 8u
#define SENDER 9u
#define KFAULT 10u
#define GFAULT 11u
#define XFAULT 12u
#define TIMEOUT 13u
#define QUANTA 6u
#define SHARED_A 14u
#define SHARED_B 15u
#define SHARED_PROC 14u
#define VM_A 16u
#define VM_B 17u
#define VM_RO 18u
#define VM_UNMAP 19u
#define VM_PROC_A 15u
#define VM_PROC_B 16u
#define SHARED_DATA 0x10010
#define SHARED_FLAGS 0x10018
/* The EL0 vector bridge uses this exact machine-state layout. */
struct native_registers {
    uint64_t x[31];
    uint64_t sp, pc, pstate;
    uint64_t fpcr, fpsr;
    __uint128_t q[32];
};

struct context {
    struct native_registers c;
    uint64_t tls, reserved;
};
_Static_assert(sizeof(struct context)==816,"native trap ABI");
_Static_assert(offsetof(struct context,tls)==800,"native TLS ABI");
_Static_assert(offsetof(struct native_registers,sp)==248,"native SP ABI");
_Static_assert(offsetof(struct native_registers,q)==288,"native SIMD ABI");
struct thread {struct context ctx;uint64_t esr,far;};
static struct vm_sched sched;
static struct thread threads[VM_THREADS];
static struct vm_sync syncobj={.owner=-1};
static struct vm_futex_queue futex_queue;
static unsigned inherited_boosts, futex_wakeups, futex_timeouts;
static unsigned core_ipi[VM_CPUS],mutex_blocked,sem_blocked,rights_denied;
static uint64_t roots[VM_PROCS][512] ALIGNED, user_l2[VM_PROCS][512] ALIGNED, user_l3[VM_PROCS][512] ALIGNED;
static uint64_t kernel_root[512] ALIGNED;
static uint8_t images[VM_PROCS][NM_IMAGE] ALIGNED, stacks[VM_THREADS][NM_STACK_PAGES*NM_PG] ALIGNED;
static struct vp_pool pool;
struct vm_soft_timer { uint64_t deadline; };
static struct vm_zone timer_zone;
static struct vm_soft_timer *timers[VM_THREADS];
static struct vp_slot arena[VM_PROCS][VP_SLOTS];
static struct pm_plan frame_plan;
static unsigned vm_live[VM_PROCS], demand_faults, cow_faults, shared_maps, tlbi_count, reclaimed;
static unsigned vm_cpu_mask;
static struct life_slot life[VM_THREADS];
static unsigned proc_busy[VM_PROCS], stack_no[VM_THREADS];
static struct vf_fs vfs;
static struct storage disk;
static struct persist persistent={.node=-1};
static struct transaction txn;
static unsigned char md_io[MD_LIMIT] ALIGNED;
static unsigned char disk_io[4096] ALIGNED, disk_elf[NM_IMAGE] ALIGNED;
static struct vf_table fds[VM_PROCS];
static char cwd[VM_PROCS][VF_PATH];
static unsigned proc_caps[VM_PROCS];
/* Serialized by the filesystem worker, retained across its disk waits. */
static struct vm_launch_data launch_data;
static struct sv_state services;
_Static_assert(SV_TASKS == VM_PROCS, "port space task count");
static unsigned phase, regression_ok, spawned, forked, joined, waited, execed, stale_denied, reused, life_cpu_mask;
static unsigned phase_demand,phase_cow,phase_reclaimed;
static uint64_t phase_start;
static uint64_t frequency, epoch, quantum;
static unsigned online, started, stop, failed, receiver_blocked, sent_cross, boot_claimed;
static unsigned core_irq[VM_CPUS];
static unsigned cpu_count, present_cpus;

static unsigned fixture_cpu(unsigned preferred) {
    return preferred % cpu_count;
}

static unsigned fixture_mask(unsigned preferred) {
    return 1u << fixture_cpu(preferred);
}
static int storage_probe_status;
static unsigned disk_write_fenced;
static struct qemu_platform board;
static struct vk_dma_pool dma_pool;
static unsigned char dma_pages[VK_DMA_MAX_PAGES * VK_DMA_PAGE_SIZE] ALIGNED;
static struct vrng entropy;
static struct vnet netdev;
static struct vn_net network;
static struct vg_device graphics;
static uint32_t framebuffer[VG_WIDTH*VG_HEIGHT] ALIGNED;
static unsigned display_owner; /* process slot + 1 */
static struct vi_device input_devices[2];
static struct vi_events input_events;
extern unsigned char __bss_end[];
static struct vk_device *block_service;
static unsigned bio_ready, bio_drained, bio_finished;
static unsigned bio_callback_mask;
static struct vm_waitq fs_waiters;
static uint32_t fs_pending_close;
static unsigned fs_active, fs_completed, fs_wait_irqs, fs_wait_sleeps;
static unsigned fs_worker_waiting, fs_concurrent_ticks, adopted_tasks, reaped_orphans;
#ifdef VM_IO_CANCEL_TEST
static int cancel_test_thread = -1;
static int fs_current_thread = -1;
#endif
extern const unsigned char worker_start[],worker_end[],ramfs_start[],ramfs_end[];
extern void secondary_entry(void);
extern int native_enter(struct context *);
void *memset(void *dst,int v,size_t n){unsigned char *p=dst;while(n--)*p++=(unsigned char)v;return dst;}
void *memcpy(void *dst,const void *src,size_t n){unsigned char *p=dst;const unsigned char *q=src;while(n--)*p++=*q++;return dst;}
static void putc(char c){while(REG(UART+0x18)&(1u<<5)){}REG(UART)=c;}
static void puts(const char *s){while(*s){if(*s=='\n')putc('\r');putc(*s++);}}
static void hex(uint64_t n){puts("0x");for(int i=60;i>=0;i-=4)putc("0123456789abcdef"[(n>>i)&15]);}
static void dec(unsigned n){char b[12];unsigned i=0;do{b[i++]=(char)('0'+n%10);n/=10;}while(n);while(i)putc(b[--i]);}
static uint64_t pa(const void *p){return (uintptr_t)p;}
static uint64_t now(void){uint64_t t;asm volatile("isb; mrs %0,cntpct_el0":"=r"(t));return t;}
static uint64_t ticks(void){return (now()-epoch)/quantum;}
static void park(void){for(;;)asm volatile("wfe":::"memory");}
static long psci(uint64_t fn,uint64_t a,uint64_t b,uint64_t c){register uint64_t x0 asm("x0")=fn,x1 asm("x1")=a,x2 asm("x2")=b,x3 asm("x3")=c;asm volatile("hvc #0":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::"memory");return (long)x0;}
static void shutdown(void){psci(0x84000008,0,0,0);park();}
void fatal_exception(uint64_t esr,uint64_t far,uint64_t pc){
    if(!__atomic_exchange_n(&failed,1,__ATOMIC_ACQ_REL)){puts("[SMP] FAIL kernel exception ESR=");hex(esr);puts(" FAR=");hex(far);puts(" PC=");hex(pc);puts("\n");}
    __atomic_store_n(&stop,1,__ATOMIC_RELEASE);shutdown();
}
static void fail(const char *s){puts("[SMP] FAIL ");puts(s);puts("\n");__atomic_store_n(&stop,1,__ATOMIC_RELEASE);shutdown();}
static void switch_root(uint64_t root){asm volatile("dsb ishst; msr ttbr0_el1,%0; isb; tlbi vmalle1; dsb ish; isb"::"r"(root):"memory");}
static void mmu_on(void){
    uint64_t tcr=25ULL|(1ULL<<8)|(1ULL<<10)|(3ULL<<12)|(25ULL<<16)|(1ULL<<23)|(1ULL<<24)|(1ULL<<26)|(3ULL<<28)|(2ULL<<30)|(2ULL<<32);
    uint64_t mair=0xff00,sctlr;
    asm volatile("dsb sy; msr mair_el1,%0; msr tcr_el1,%1; msr ttbr0_el1,%2; isb; tlbi vmalle1; dsb sy; ic iallu; dsb sy; isb"::"r"(mair),"r"(tcr),"r"(pa(kernel_root)):"memory");
    asm volatile("mrs %0,sctlr_el1":"=r"(sctlr));sctlr|=0x100d;
    asm volatile("msr sctlr_el1,%0; isb"::"r"(sctlr):"memory");
}
static void tables(void){
    kernel_root[0]=0x401|UXN|PXN; /* 0..1GiB, device, privileged only */
    kernel_root[1]=0x40000000ULL|0x705|UXN; /* RAM identity, privileged only */
}
static uint64_t user_page(const void *p,unsigned perm){uint64_t d=pa(p)|0x707|NG|USER|PXN;if(!(perm&NM_W))d|=RO;if(!(perm&NM_X))d|=UXN;return d;}
/* Non-global user translations, fixed unique 8-bit ASIDs; kernel mappings global.
 * Retain conservative local full invalidation at dispatch. Live updates use
 * broadcast VAAE1IS (all ASIDs, inner shareable), with break-before-make. */
static uint64_t proc_root(unsigned p){return pa(roots[p])|((uint64_t)(p+1)<<48);}
static void invalidate_va(uint64_t va){uint64_t operand=va>>12;asm volatile("dsb ishst; tlbi vaae1is,%0; dsb ish; isb"::"r"(operand):"memory");tlbi_count++;}
static void replace_page(unsigned p,unsigned j,uint64_t d){
    uint64_t *pte=&user_l3[p][NM_PAGES+j];uint64_t va=VP_BASE+(uint64_t)j*VP_SIZE;
    if(*pte){*pte=0;invalidate_va(va);}
    if(d){*pte=d;invalidate_va(va);}
}
static uint64_t slot_desc(const struct vp_slot *v){return v->frame?user_page(vp_address(&pool,v->frame),v->cow?(v->perm&~VP_W):v->perm):0;}
static unsigned frame_new(void){unsigned f=vp_alloc(&pool);if(f)memset(vp_address(&pool,f),0,VP_SIZE);return f;}
static void frame_drop(unsigned f){if(f&&vp_put(&pool,f))fail("page refcount");}
static void unmap_slot(unsigned p,unsigned j){struct vp_slot *v=&arena[p][j];replace_page(p,j,0);frame_drop(v->frame);*v=(struct vp_slot){0};}
static int map_anon(unsigned p,uint64_t a,uint64_t len,uint64_t prot){
    unsigned j,n;if(vp_range(a,len,&j,&n)||!vp_perm(prot))return -22;
    for(unsigned k=j;k<j+n;k++)if(arena[p][k].perm)return -17;
    for(unsigned k=j;k<j+n;k++)arena[p][k].perm=(unsigned char)prot;
    return 0;
}
static int map_change(unsigned p,uint64_t a,uint64_t len,uint64_t prot,int remove){
    unsigned j,n;if(vp_range(a,len,&j,&n)||(!remove&&!vp_perm(prot)))return -22;
    for(unsigned k=j;k<j+n;k++){if(!arena[p][k].perm)return -2;if(!remove&&arena[p][k].max_perm&&(prot&~arena[p][k].max_perm))return -13;}
    for(unsigned k=j;k<j+n;k++){struct vp_slot *v=&arena[p][k];if(remove)unmap_slot(p,k);else{v->perm=(unsigned char)prot;replace_page(p,k,slot_desc(v));}}
    return 0;
}
/* Only expected lower-EL data aborts; never turn a guard or kernel fault into a mapping. */
static int resolve_fault(unsigned p,uint64_t va,uint64_t esr,unsigned cpu){
    if((esr>>26)!=0x24||va<VP_BASE||va-VP_BASE>=VP_SLOTS*VP_SIZE||(esr&(1u<<10)))return 0;
    unsigned fsc=esr&63u;int write=!!(esr&(1u<<6));
    if(!((fsc>=4&&fsc<=7)||(fsc>=12&&fsc<=15)))return 0;
    unsigned j=(unsigned)((va-VP_BASE)/VP_SIZE);struct vp_slot *v=&arena[p][j];
    if(!(v->perm&VP_R)||(write&&!(v->perm&VP_W)))return 0;
    if(!v->frame){unsigned f=frame_new();if(!f)return 0;v->frame=f;replace_page(p,j,slot_desc(v));demand_faults++;}
    else if(write&&v->cow){unsigned old=v->frame;if(pool.refs[old-1]>1){unsigned f=frame_new();if(!f)return 0;memcpy(vp_address(&pool,f),vp_address(&pool,old),VP_SIZE);v->frame=f;v->cow=0;replace_page(p,j,slot_desc(v));frame_drop(old);}else{v->cow=0;replace_page(p,j,slot_desc(v));}cow_faults++;}
    else { /* A sibling may have resolved a fault while this CPU waited on the lock. */
        invalidate_va(VP_BASE+(uint64_t)j*VP_SIZE);
    }
    vm_cpu_mask|=1u<<cpu;return 1;
}
static void seed_pair(unsigned j,int cow,uint64_t initial){
    unsigned f=frame_new();if(!f||vp_ref(&pool,f))fail("VM seed");
    *(uint64_t *)vp_address(&pool,f)=initial;
    for(unsigned p=VM_PROC_A;p<=VM_PROC_B;p++){arena[p][j]=(struct vp_slot){.frame=f,.perm=VP_R|VP_W,.cow=(unsigned char)cow};replace_page(p,j,slot_desc(&arena[p][j]));}
    if(!cow)shared_maps++;
}
static void reap_arena(unsigned p){for(unsigned j=0;j<VP_SLOTS;j++)if(arena[p][j].perm)unmap_slot(p,j);reclaimed++;}
static int load_elf(unsigned i,unsigned p,unsigned n,unsigned mode,unsigned peer,const unsigned char *elf,size_t len){
    struct thread *t=&threads[i];uint8_t perm[NM_PAGES];uint64_t entry;
    if(nm_elf_plan(elf,len,perm,&entry))return -1;
    memset(t,0,sizeof(*t));memset(stacks[i],0,sizeof(stacks[i]));
    if(!n){
        memset(images[p],0,sizeof(images[p]));
        memset(roots[p],0,sizeof(roots[p]));memset(user_l2[p],0,sizeof(user_l2[p]));memset(user_l3[p],0,sizeof(user_l3[p]));
        const NmElf64Ehdr *e=(const void *)elf;const NmElf64Phdr *ph=(const void *)(elf+e->e_phoff);
        for(unsigned j=0;j<e->e_phnum;j++)if(ph[j].p_type==NM_PT_LOAD&&ph[j].p_filesz)memcpy(images[p]+ph[j].p_vaddr-NM_BASE,elf+ph[j].p_offset,(size_t)ph[j].p_filesz);
        roots[p][0]=kernel_root[0];roots[p][1]=kernel_root[1];roots[p][2]=pa(user_l2[p])|3;user_l2[p][0]=pa(user_l3[p])|3;
        for(unsigned j=0;j<NM_PAGES;j++)if(perm[j])user_l3[p][j]=user_page(images[p]+j*NM_PG,perm[j]);
        for(unsigned j=0;j<NM_IMAGE;j+=64)asm volatile("dc cvau,%0"::"r"(images[p]+j):"memory");
    }
    unsigned top=512-n*(NM_STACK_PAGES+1);
    if(top<=NM_PAGES+NM_STACK_PAGES)return -1;
    for(unsigned j=0;j<NM_STACK_PAGES;j++)user_l3[p][top-NM_STACK_PAGES+j]=user_page(stacks[i]+j*NM_PG,NM_R|NM_W);
    t->ctx.c.pc=entry;t->ctx.c.sp=NM_BASE+(uint64_t)top*NM_PG;t->ctx.c.pstate=0x340;
    t->ctx.c.x[0]=mode;t->ctx.c.x[1]=i+1;t->ctx.c.x[2]=peer;stack_no[i]=n;
    asm volatile("dsb ish; ic ialluis; dsb ish; isb":::"memory");return 0;
}
static int load_image(unsigned i,unsigned p,unsigned n,unsigned mode,unsigned peer){return load_elf(i,p,n,mode,peer,worker_start,(size_t)(worker_end-worker_start));}
static int load(unsigned i,unsigned mode,unsigned peer){
    unsigned p=i==SHARED_B?SHARED_PROC:i>=VM_A?i-1:i;
    sched.thread[i].proc=p;unsigned n=sched.proc[p].threads++;vm_live[p]++;
    return load_image(i,p,n,mode,peer);
}
static void invalidate_asid(unsigned p){uint64_t a=(uint64_t)(p+1)<<48;asm volatile("dsb ishst; tlbi aside1is,%0; dsb ish; isb"::"r"(a):"memory");}
static void clear_stack(unsigned i){
    unsigned p=sched.thread[i].proc,top=512-stack_no[i]*(NM_STACK_PAGES+1);
    for(unsigned j=top-NM_STACK_PAGES;j<top;j++){user_l3[p][j]=0;invalidate_va(NM_BASE+(uint64_t)j*NM_PG);}
}
static void reset_slot(unsigned i,unsigned p){
    sched.thread[i]=(struct vm_slot){.owner=-1,.last=-1,.queued=-1,.affinity=VM_ALL,.priority=1,.proc=p};
}
/* Dynamic lifecycle phase: four root tasks, at most one outstanding child or
 * sibling each. Children cannot create descendants in this ABI. */
static int parent_ok(unsigned i){return phase==2 ? (i==0||(i>=CHILD_FIRST&&life[i].kind==1)) : phase==1&&i>=TEST_THREADS&&i<CHILD_FIRST;}
static int64_t create_child(unsigned parent,unsigned kind,unsigned clone){
    if(!parent_ok(parent))return -13;
    unsigned pp=sched.thread[parent].proc;
    for(unsigned j=CHILD_FIRST;j<VM_THREADS;j++)if(life[j].kind&&!life[j].orphan&&life[j].owner==parent)return -16;
    unsigned i,p=pp;for(i=CHILD_FIRST;i<VM_THREADS;i++)if(sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation!=UINT32_MAX)break;
    if(i==VM_THREADS)return -11;
    if(kind==1){for(p=PROC_FIRST;p<VM_PROCS;p++)if(!proc_busy[p])break;if(p==VM_PROCS)return -11;}
    if(life_open(&life[i],parent,kind))return -11;
    if(life[i].generation>1)reused++;
    reset_slot(i,p);
    if(kind==1){proc_busy[p]=1;sched.proc[p]=(struct vm_proc){0};invalidate_asid(p);}
    unsigned n=kind==1?0:1;
    if(load_image(i,p,n,kind==1?14:16,parent+1))fail("dynamic ELF load");
    sched.proc[p].threads++;vm_live[p]++;
    if(clone){
        /* Parent is the sole running thread of its task. Clone the saved
         * trap context, private ELF backing and stack, share arena by COW. */
        if(kind!=1||vm_live[pp]!=1)fail("fork invariant");
        memcpy(images[p],images[pp],NM_IMAGE);memcpy(stacks[i],stacks[parent],sizeof(stacks[i]));
        threads[i].ctx=threads[parent].ctx;threads[i].ctx.c.x[0]=0;
        for(unsigned j=0;j<VP_SLOTS;j++)if(arena[pp][j].perm){
            struct vp_slot *v=&arena[pp][j];
            if(v->frame){if(vp_ref(&pool,v->frame))fail("fork refcount");v->cow=1;replace_page(pp,j,slot_desc(v));}
            arena[p][j]=*v;replace_page(p,j,slot_desc(v));
        }
        for(unsigned j=0;j<NM_IMAGE;j+=64)asm volatile("dc cvau,%0"::"r"(images[p]+j):"memory");
        asm volatile("dsb ish; ic ialluis; dsb ish; isb":::"memory");forked++;
    }else if(kind==1)spawned++;
    if(vm_ready(&sched,i))fail("child queue");
    return (int64_t)life_handle(&life[i],i);
}
static int64_t collect_child(unsigned parent,uint64_t h,unsigned kind){
    int idx=life_decode(life,CHILD_FIRST,VM_THREADS,h,parent,kind);
    if(idx<0){stale_denied++;return -3;}
    unsigned i=(unsigned)idx;struct vm_slot *t=&sched.thread[i];
    if(t->state!=DONE&&t->state!=FAULT)return -11;
    if(phase==2 && (fs_pending_close & (UINT32_C(1) << t->proc))) return -11;
    int status=t->state==FAULT?128+VM_SIGSEGV:t->status;unsigned p=t->proc;
    if(t->owner!=-1||t->queued!=-1)fail("reap ownership");
    if(kind==1){if(vm_live[p])fail("reap live process");invalidate_asid(p);proc_busy[p]=0;sched.proc[p]=(struct vm_proc){0};waited++;}
    else {if(!vm_live[p]||sched.proc[p].threads<2)fail("join count");sched.proc[p].threads--;joined++;}
    life_close(&life[i]);reset_slot(i,0);return status;
}
static int exec_child(unsigned i){
    unsigned p=sched.thread[i].proc;
    if(i<CHILD_FIRST||life[i].kind!=1||vm_live[p]!=1)return -13;
    for(unsigned j=0;j<VP_SLOTS;j++)if(arena[p][j].perm)unmap_slot(p,j);
    invalidate_asid(p);if(load_image(i,p,0,15,0))fail("exec load");execed++;return 0;
}
static void gic_dist(void){REG(GICD)=0;REG(GICD)=1;asm volatile("dsb sy":::"memory");}
static void timer_off(void){asm volatile("msr cntp_ctl_el0,xzr; isb":::"memory");}
static void gic_cpu(void){
    timer_off();REG(GICC)=0;REG(GICD+0x180)=1u<<30;REG(GICD+0x280)=1u<<30;
    *(volatile uint8_t *)(GICD+0x400+30)=0x80;
    *(volatile uint8_t *)(GICD+0x400+1)=0x40;
    REG(GICD+0x100)=1u<<30;REG(GICC+4)=0xff;REG(GICC+8)=0;REG(GICC)=1;
    asm volatile("dsb sy; isb":::"memory");
}
static void ipi(unsigned mask){asm volatile("dsb ishst":::"memory");REG(GICD+0xf00)=(mask<<16)|1;asm volatile("dsb sy":::"memory");}
static void timer_on_for(uint64_t interval) {
    uint64_t enable = 1;
    asm volatile("msr cntp_tval_el0,%0; msr cntp_ctl_el0,%1; isb"
                 :: "r"(interval), "r"(enable) : "memory");
}
static void timer_on(void) { timer_on_for(quantum); }
static void gic_block_enable(const struct vk_device *device) {
    unsigned id = device->irq;
    /* Register the discovered SPI, routed to the filesystem worker on CPU 0. */
    unsigned bank = (id / 32) * 4;
    unsigned config = GICD + 0xc00 + (id / 16) * 4;
    unsigned edge = 2u << ((id % 16) * 2);
    REG(config) = (REG(config) & ~edge) | (device->irq_edge ? edge : 0);
    *(volatile uint8_t *)(GICD + 0x800 + id) = 1;
    *(volatile uint8_t *)(GICD + 0x400 + id) = 0x60;
    REG(GICD + 0x100 + bank) = 1u << (id % 32);
    vio_barrier();
}

static int qemu_uart_probe(const struct vk_device *device) {
    return device->mmio == QEMU_UART_BASE ? 0 : -19;
}

static int qemu_uart_attach(struct vk_device *device) {
    uart_mmio = (uintptr_t)device->mmio;
    return 0;
}

static const struct vk_driver qemu_uart_driver = {
    .compatible = "arm,pl011", .kind = VK_SERIAL,
    .probe = qemu_uart_probe, .attach = qemu_uart_attach
};

static int qemu_rtc_probe(const struct vk_device *device) {
    return device->mmio == QEMU_RTC_BASE ? 0 : -19;
}

static int qemu_rtc_attach(struct vk_device *device) {
    rtc_mmio = (uintptr_t)device->mmio;
    return 0;
}

static const struct vk_driver qemu_rtc_driver = {
    .compatible = "arm,pl031", .kind = VK_CLOCK,
    .probe = qemu_rtc_probe, .attach = qemu_rtc_attach
};

static int virtio_block_probe(const struct vk_device *device) {
    if (__atomic_load_n(&vio_online, __ATOMIC_ACQUIRE)) return -19;
    return vio_probe((uintptr_t)device->mmio);
}

static int virtio_block_attach(struct vk_device *device) {
    int result = vio_init(&disk.cache.dev, &dma_pool, (uintptr_t)device->mmio, device->irq);
    if (!result) gic_block_enable(device);
    return result;
}

static void virtio_block_shutdown(struct vk_device *device) {
    (void)device;
    vio_shutdown(&dma_pool);
}

static const struct vk_driver virtio_block_driver = {
    .compatible = "virtio,mmio", .kind = VK_BLOCK,
    .probe = virtio_block_probe, .attach = virtio_block_attach,
    .shutdown = virtio_block_shutdown
};

static int virtio_rng_probe(const struct vk_device *device) {
    if (entropy.queue) return -19;
    return vmmio_probe((uintptr_t)device->mmio, 4);
}

static int virtio_rng_attach(struct vk_device *device) {
    return vrng_attach(&entropy, &dma_pool, (uintptr_t)device->mmio);
}

static void virtio_rng_shutdown(struct vk_device *device) {
    (void)device;
    if (vrng_shutdown(&entropy, &dma_pool)) fail("entropy shutdown");
}

static const struct vk_driver virtio_rng_driver = {
    .compatible = "virtio,mmio", .kind = VK_ENTROPY,
    .probe = virtio_rng_probe, .attach = virtio_rng_attach,
    .shutdown = virtio_rng_shutdown
};

/* QEMU user-mode networking profile: static private IPv4. No physical NIC
 * or DHCP support is implied. Polling is bounded and nonblocking. */
static int virtio_net_probe(const struct vk_device *device){if(netdev.queue)return -19;return vmmio_probe((uintptr_t)device->mmio,1);}
static int virtio_net_attach(struct vk_device *device){uint8_t mac[6];int r=vnet_attach(&netdev,&dma_pool,(uintptr_t)device->mmio,mac);if(!r){vn_init(&network,mac,VM_IPV4(10,0,2,15),VM_IPV4(255,255,255,0),VM_IPV4(10,0,2,2),vnet_send,&netdev);puts("[NET] VirtIO Net online; static IPv4 10.0.2.15\n");}return r;}
static void virtio_net_shutdown(struct vk_device *device){(void)device;if(vnet_shutdown(&netdev,&dma_pool))fail("net shutdown");}
static const struct vk_driver virtio_net_driver={.compatible="virtio,mmio",.kind=VK_NETWORK,.probe=virtio_net_probe,.attach=virtio_net_attach,.shutdown=virtio_net_shutdown};

static int virtio_gpu_probe(const struct vk_device *device){if(graphics.dma)return -19;return vmmio_probe((uintptr_t)device->mmio,16);}
static int virtio_gpu_attach(struct vk_device *device){uint64_t fb=pa(framebuffer);if(fb<board.ram_base||fb>board.ram_base+board.ram_size||VG_BYTES>board.ram_base+board.ram_size-fb)return -22;int r=vg_attach(&graphics,&dma_pool,(uintptr_t)device->mmio,fb);if(!r)puts("[DISPLAY] VirtIO GPU scanout 640x480 XRGB8888\n");return r;}
static void virtio_gpu_shutdown(struct vk_device *device){(void)device;if(vg_shutdown(&graphics,&dma_pool))fail("graphics shutdown");}
static const struct vk_driver virtio_gpu_driver={.compatible="virtio,mmio",.kind=VK_GRAPHICS,.probe=virtio_gpu_probe,.attach=virtio_gpu_attach,.shutdown=virtio_gpu_shutdown};
static int virtio_input_probe(const struct vk_device *device){if(input_devices[0].dma&&input_devices[1].dma)return -19;return vmmio_probe((uintptr_t)device->mmio,18);}
static int virtio_input_attach(struct vk_device *device){for(unsigned i=0;i<2;i++)if(!input_devices[i].dma){int r=vi_attach(&input_devices[i],&dma_pool,(uintptr_t)device->mmio);if(!r)puts("[INPUT] VirtIO input online\n");return r;}return -28;}
static void virtio_input_shutdown(struct vk_device *device){for(unsigned i=0;i<2;i++)if(input_devices[i].dma&&input_devices[i].base==device->mmio){if(vi_shutdown(&input_devices[i],&dma_pool))fail("input shutdown");return;}}
static const struct vk_driver virtio_input_driver={.compatible="virtio,mmio",.kind=VK_INPUT,.probe=virtio_input_probe,.attach=virtio_input_attach,.shutdown=virtio_input_shutdown};
static void display_release(unsigned p){if(display_owner==p+1){display_owner=0;input_events.head=input_events.count=0;}}
static void display_poll(void){vg_service(&graphics);for(unsigned i=0;i<2;i++)vi_poll(&input_devices[i],&input_events);if(!display_owner)input_events.head=input_events.count=0;}

static void entropy_boot_test(void) {
    struct vk_device *device = vk_acquire(&board.registry, VK_ENTROPY);
    if (!device) return;
    unsigned char first[32], second[32];
    if (vrng_read(&entropy, first, sizeof(first)) || vrng_read(&entropy, second, sizeof(second)))
        fail("VirtIO entropy read");
    unsigned difference = 0;
    for (unsigned i = 0; i < sizeof(first); i++) difference |= first[i] ^ second[i];
    if (!difference || vk_release(device)) fail("VirtIO entropy completion");
    puts("[VIBEKIT] PASS VirtIO entropy via DMA\n");
}

static void physical_memory_init(uintptr_t dtb, size_t dtb_size) {
    uint64_t kernel_end = (uintptr_t)__bss_end;
    if (kernel_end <= board.ram_base ||
        pm_add_range(&board.fixed, board.ram_base, kernel_end - board.ram_base) ||
        pm_add_range(&board.fixed, dtb, dtb_size) ||
        pm_make_plan(&frame_plan, board.ram_base, board.ram_size, &board.fixed))
        fail("physical memory plan");
    vp_init(&pool, (uint16_t *)(uintptr_t)frame_plan.ref_table, frame_plan.pages, frame_plan.base);
    for (unsigned i = 0; i < frame_plan.fixed.count; i++) {
        struct pm_range region = frame_plan.fixed.reserved[i];
        unsigned first = (unsigned)((region.start - frame_plan.base) / VP_SIZE);
        if (vp_reserve(&pool, first, (unsigned)(region.size / VP_SIZE))) fail("reserve physical frames");
    }
    if (!vp_free_count(&pool) || zone_init(&timer_zone, &pool, sizeof(struct vm_soft_timer)))
        fail("physical memory services");
    puts("[PMM] PASS RAM-sized frame pool; total=");
    dec(pool.count);
    puts(" reserved=");dec(pool.reserved);
    puts(" ref bytes=");dec((unsigned)frame_plan.ref_bytes);puts("\n");
}

static void platform_init(uintptr_t dtb) {
    struct fdt_view view;
    if (dtb < QEMU_RAM_BASE || dtb >= QEMU_RAM_LIMIT || (dtb & 7)) fail("bad DTB address");
    size_t capacity = QEMU_RAM_LIMIT - dtb;
    if (capacity > QEMU_DTB_LIMIT) capacity = QEMU_DTB_LIMIT;
    if (fdt_open(&view, (const void *)dtb, capacity) || qemu_read_tree(&board, &view))
        fail("bad QEMU Device Tree");
    uint64_t ram_end = board.ram_base + board.ram_size;
    if (dtb >= ram_end || view.total_size > ram_end - dtb ||
        (uintptr_t)__bss_end > ram_end) fail("DTB RAM bounds");

    physical_memory_init(dtb, view.total_size);
    if (vk_dma_init(&dma_pool, dma_pages, (uintptr_t)dma_pages, sizeof(dma_pages)))
        fail("DMA pool initialization");
    if (vk_add_driver(&board.registry, &qemu_uart_driver) ||
        vk_add_driver(&board.registry, &virtio_block_driver) ||
        vk_add_driver(&board.registry, &virtio_rng_driver) ||
        vk_add_driver(&board.registry, &virtio_net_driver) ||
        vk_add_driver(&board.registry, &virtio_gpu_driver) ||
        vk_add_driver(&board.registry, &virtio_input_driver) ||
        vk_add_driver(&board.registry, &qemu_rtc_driver)) fail("driver registration");
    storage_probe_status = -19;
    for (unsigned i = 0; i < board.registry.device_count; i++) {
        struct vk_device *device = &board.registry.devices[i];
        int result = vk_attach(&board.registry, device);
        if (device->driver == &virtio_block_driver) storage_probe_status = 0;
        else if (result != -19 && result) {
            if (fdt_eq(device->compatible, "virtio,mmio") && VMMIO((uintptr_t)device->mmio, 8) == 2)
                storage_probe_status = result;
            else fail("device attach");
        }
    }
    struct vk_device *console = vk_acquire(&board.registry, VK_SERIAL);
    if (!console || vk_release(console)) fail("missing PL011 console");
    block_service = vk_acquire(&board.registry, VK_BLOCK);
    if (!block_service && !storage_probe_status) fail("missing block service");
    puts("[VIBEKIT] PASS Device Tree, PL011 and VirtIO matching; RAM MiB=");
    dec((unsigned)(board.ram_size >> 20));
    puts("\n");
    entropy_boot_test();
}

static int irq_ack(void) {
    uint32_t token = REG(GICC + 0xc);
    unsigned id = token & 1023;
    if (id == 30) timer_off();
    if (__atomic_load_n(&vio_online, __ATOMIC_ACQUIRE) && id == vio_irq_id())
        vio_service(1);
    if (id < 1020) {
        REG(GICC + 0x10) = token;
        vio_barrier();
    }
    return (int)id;
}

/* WFI can wake on a pending IRQ with PSTATE.I set. IRQ delivery stays
 * masked until the ordinary dispatch bridge restores an EL0 context. */
static int sleep_until_irq(uint64_t interval) {
    timer_on_for(interval);
    asm volatile("wfi" ::: "memory");
    int id = irq_ack();
    timer_off();
    return id;
}

/* The filesystem worker runs on the target CPU of the VirtIO SPI. No
 * filesystem or scheduler spinlock is held while a storage BIO is pending. */
static int fs_block_wait(bio_id id, unsigned char *out) {
    int result = vio_reap(0, id, out);
    if (result != -11) return result;
    unsigned in_worker = fs_active;
    __atomic_store_n(&fs_worker_waiting, 1, __ATOMIC_RELEASE);
    vm_unlock(&sched);
    do {
        int irq = sleep_until_irq(quantum);
        if (in_worker) {
            fs_wait_sleeps++;
            if (irq == (int)vio_irq_id()) fs_wait_irqs++;
        }
        /* Tick wakeups also enforce the queue deadline. */
        vio_service(0);
        result = vio_reap(0, id, out);
    } while (result == -11);
    vm_lock(&sched);
    __atomic_store_n(&fs_worker_waiting, 0, __ATOMIC_RELEASE);
    return result;
}

#ifdef VM_BIO_TEST
#define BIO_TEST_SECTORS 64u
static const unsigned char bio_test_mark[] = "VIBEMACH-BIO-v1";
static void bio_test_check_disk(void) {
    unsigned char sector[BLOCK_SECTOR_SIZE];
    if (storage_probe_status || !vio_writable || vio_sectors != BIO_TEST_SECTORS ||
        vio_sync(BIO_READ, 0, sector, 0)) fail("BIO raw fixture");
    for (unsigned i = 0; i < sizeof(bio_test_mark); i++)
        if (sector[i] != bio_test_mark[i]) fail("BIO raw fixture marker");
}

static void bio_test_finish(void) {
    unsigned char data[BLOCK_SECTOR_SIZE];
    bio_id id;
    struct bio bio = { .op = BIO_READ, .sector = 16 };
    if (vio_sync(BIO_READ, bio.sector, data, 0) != -5) fail("BIO injected EIO");
    if (vio_sync(BIO_READ, 0, data, 0)) fail("BIO recovery after request error");
    bio.sector = 0;
    if (vio_submit(0, &bio, &id) || vio_abandon(0, id) ||
        vio_reap(0, id, data) != -2) fail("BIO abandoned request");
    uint64_t deadline = now() + frequency;
    while (vio_inflight) {
        irq_ack();
        vio_service(0);
        if (now() >= deadline) fail("BIO abandoned DMA drain");
    }
    if (vio_reap(0, id, data) != -2 || vio_sync(BIO_FLUSH, 0, 0, 0))
        fail("BIO abandon retirement");
    puts("[BIO] PASS injected EIO, follow-up read, abandoned DMA, flush\n");
}

static void bio_test_timeout(void) {
    /* Queue exactly one request without kicking the device. Exercise the
     * production timer and retirement path with no completion interrupt. */
    unsigned char data[BLOCK_SECTOR_SIZE];
    struct bio bio = { .op = BIO_READ, .sector = 0 };
    bio_id rejected;
    vio_test_defer_notify = 1;
    vm_lock(&sched);
    if (vio_sync(BIO_READ, 0, data, 0) != -110 ||
        vio_submit(0, &bio, &rejected) != -5) fail("BIO timeout fence");
    if (!fs_concurrent_ticks) fail("BIO starvation during I/O");
    puts("[BIO] PASS timeout, fenced transport, concurrent timer preemptions=");
    dec(fs_concurrent_ticks);
    puts("\n");
    vm_unlock(&sched);
    shutdown();
}
#endif

static void bio_complete_test(bio_id id, int status, void *ctx) {
    if (!id || status) fail("BIO read callback");
    unsigned cpu = (unsigned)(uintptr_t)ctx;
    __atomic_fetch_or(&bio_callback_mask, 1u << cpu, __ATOMIC_RELEASE);
}

static void bio_smp_test(unsigned cpu) {
    if (storage_probe_status) return;
    const struct block_async *async = disk.cache.dev.async;
    struct bio bio = { .op = BIO_READ, .complete = bio_complete_test, .context = (void *)(uintptr_t)cpu };
    bio_id first, second;
    if (async->submit(0, &bio, &first)) fail("BIO SMP callback submit");
    bio.complete = 0;
    bio.context = 0;
#ifdef VM_BIO_TEST
    unsigned char sent[BLOCK_SECTOR_SIZE];
    for (unsigned j = 0; j < BLOCK_SECTOR_SIZE; j++) sent[j] = (uint8_t)(cpu * 37 + j);
    bio.op = BIO_WRITE;
    bio.sector = cpu + 1;
    bio.data = sent;
#endif
    if (async->submit(0, &bio, &second)) fail("BIO SMP second submit");
    bio = (struct bio){ .op = BIO_READ };
    __atomic_fetch_or(&bio_ready, 1u << cpu, __ATOMIC_RELEASE);
    uint64_t deadline = now() + 3 * frequency;
    if (cpu == 0) {
        while (__atomic_load_n(&bio_ready, __ATOMIC_ACQUIRE) != present_cpus) {
            if (now() >= deadline) fail("BIO SMP submit deadline");
            asm volatile("yield");
        }
        bio_id extra[VIO_SLOTS], rejected;
        unsigned extra_count = VIO_SLOTS - 2 * cpu_count;
        for (unsigned j = 0; j < extra_count; j++)
            if (async->submit(0, &bio, &extra[j])) fail("BIO extra submit");
        if (async->submit(0, &bio, &rejected) != -11) fail("BIO queue backpressure");
#ifdef VM_BIO_TEST
        struct bio flush = { .op = BIO_FLUSH };
        if (async->submit(0, &flush, &rejected) != -11) fail("BIO early flush");
#endif
        bio.sector = disk.cache.dev.sectors;
        if (async->submit(0, &bio, &rejected) != -22) fail("BIO range validation");
        for (;;) {
            if (now() >= deadline) fail("BIO IRQ completion deadline");
            irq_ack();
            vio_notify();
            /* CPU 0 is the only consumer of used entries in this test. */
            if (!vio_inflight && bio_callback_mask == present_cpus) break;
        }
        if (!vio_interrupts) fail("BIO IRQ was not delivered");
        for (unsigned j = 0; j < extra_count; j++)
            if (async->reap(0, extra[j], 0)) fail("BIO extra reap");
        __atomic_store_n(&bio_drained, 1, __ATOMIC_RELEASE);
    }
    while (!__atomic_load_n(&bio_drained, __ATOMIC_ACQUIRE)) {
        if (now() >= deadline) fail("BIO callback deadline");
        asm volatile("yield");
    }
    unsigned char a[BLOCK_SECTOR_SIZE], b[BLOCK_SECTOR_SIZE];
    if (async->reap(0, first, a) || async->reap(0, second, b))
        fail("BIO reap");
#ifdef VM_BIO_TEST
    if (vio_sync(BIO_READ, cpu + 1, b, 0)) fail("BIO readback");
    for (unsigned j = 0; j < BLOCK_SECTOR_SIZE; j++)
        if (sent[j] != b[j]) fail("BIO written data mismatch");
#else
    for (unsigned j = 0; j < BLOCK_SECTOR_SIZE; j++)
        if (a[j] != b[j]) fail("BIO data mismatch");
#endif
    if (async->reap(0, first, a) != -2) fail("BIO stale handle");
    __atomic_fetch_or(&bio_finished, 1u << cpu, __ATOMIC_RELEASE);
    if (cpu == 0) {
        while (__atomic_load_n(&bio_finished, __ATOMIC_ACQUIRE) != present_cpus) {
            if (now() >= deadline) fail("BIO SMP reap deadline");
            /* A later used entry may raise an IRQ after the final callback. */
            irq_ack();
        }
#ifdef VM_BIO_TEST
        puts("[BIO] PASS four CPUs, concurrent reads and writes, flush ordering and backpressure\n");
        bio_test_finish();
#else
        puts("[BIO] PASS eight in-flight reads, backpressure, IRQ, callbacks, stale handles; CPUs=");
        dec(cpu_count);puts("\n");
#endif
    }
}
/* Only called while locked. RUNNING contexts are never written by another CPU. */
static void enqueue(unsigned i){if(vm_ready(&sched,i))fail("run queue invariant");}
static int64_t pipe_io(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c);
static int64_t port_receive(unsigned i,uint64_t h,uint64_t dest);
static int64_t exception_receive(unsigned i,uint64_t h,uint64_t dest);
static void reap_orphans(void) {
    for (unsigned i = CHILD_FIRST; i < VM_THREADS; i++) {
        if (!life[i].orphan) continue;
        int64_t result = collect_child(0, life_handle(&life[i], i), 1);
        if (result == -11) continue;
        if (result < 0) fail("orphan collection");
        reaped_orphans++;
    }
}

static void drop_timer(unsigned thread) {
    struct vm_soft_timer *timer = timers[thread];
    if (!timer) return;
    timers[thread] = 0;
    if (zone_free(&timer_zone, timer)) fail("software timer release");
}

static void wake(uint64_t tick){
    for(unsigned i=0;i<VM_THREADS;i++){
        struct vm_slot *s=&sched.thread[i];uint64_t *x=threads[i].ctx.c.x;
        if(s->state==WAIT){struct vm_msg m;if(!vm_recv(&sched,i,s->wait_port,&m)){x[0]=0;x[1]=m.from;x[2]=m.value;enqueue(i);}
            else if(tick>=s->deadline){x[0]=(uint64_t)-110;enqueue(i);}}
        else if(s->state==PIPE_WAIT&&!fs_active){int64_t r=pipe_io(i,x[8],x[0],x[1],x[2]);if(r!=-11){x[0]=(uint64_t)r;enqueue(i);}}
        else if(s->state==PORT_WAIT){int64_t r=x[8]==VM_SYS_EXCEPTION_RECEIVE?exception_receive(i,x[0],x[1]):port_receive(i,x[0],x[1]);if(r!=-11||tick>=s->deadline){x[0]=(uint64_t)(r==-11?-110:r);enqueue(i);}}
        else if(s->state==SLEEP&&tick>=s->deadline){x[0]=0;enqueue(i);}
        else if(s->state==NANO_SLEEP&&now()>=timers[i]->deadline){drop_timer(i);x[0]=0;enqueue(i);}
        else if(s->state==CHILD_EVENT_WAIT&&(s->child_event||tick>=s->deadline)){
            x[0]=s->child_event?VM_SIGCHLD:(uint64_t)-110;
            s->child_event=0;
            enqueue(i);
        }
        else if(s->state==FUTEX_WAIT&&tick>=s->deadline){
            futex_remove(&futex_queue,i);x[0]=(uint64_t)-110;
            enqueue(i);futex_timeouts++;
        }
        else if(s->state==SEM_WAIT&&!vm_sem_take(&syncobj)){x[0]=0;enqueue(i);}
        else if(s->state==JOIN_WAIT){int64_t rc=collect_child(i,life[i].waiting,s->wait_port);if(rc!=-11){life[i].waiting=0;x[0]=(uint64_t)rc;enqueue(i);}}
    }
    int waiter = vm_mutex_next(&sched, &syncobj);
    if (waiter >= 0) {
        if (vm_mutex_take(&syncobj, (unsigned)waiter)) fail("mutex handoff");
        threads[waiter].ctx.c.x[0] = 0;
        enqueue((unsigned)waiter);
    }
    inherited_boosts += vm_mutex_refresh(&sched, &syncobj);
    if (phase == 2) reap_orphans();
}
/* Copy only resident EL0 user pages. No raw user VA dereferences, no COW
 * bypass, and no MMIO or kernel mappings. Full range checked before I/O. */
static int user_check(unsigned p,uint64_t a,unsigned n,int write){
    if(!n)return 0;if(a<NM_BASE||a-NM_BASE>=0x200000||n>0x200000-(a-NM_BASE))return -14;
    for(unsigned j=(unsigned)((a-NM_BASE)/NM_PG);j<=(unsigned)((a-NM_BASE+n-1)/NM_PG);j++){
        uint64_t d=user_l3[p][j];if((d&3)!=3||!(d&USER)||(write&&(d&RO)))return -14;
    }return 0;
}
static void user_copy(unsigned p,uint64_t a,void *buf,unsigned n,int out){
    unsigned char *b=buf;while(n){unsigned j=(unsigned)((a-NM_BASE)/NM_PG),off=(unsigned)(a&(NM_PG-1)),k=NM_PG-off;if(k>n)k=n;
        void *v=(void *)(uintptr_t)((user_l3[p][j]&0x0000fffffffff000ULL)+off);
        if(out)memcpy(v,b,k);else memcpy(b,v,k);a+=k;b+=k;n-=k;
    }
}
static enum vm_state futex_svc(unsigned thread, uint64_t tick) {
    struct vm_slot *slot = &sched.thread[thread];
    uint64_t *x = threads[thread].ctx.c.x;
    uint64_t addr = x[0];
    unsigned proc = slot->proc;
    int64_t result;
    if (addr & 3) result = -22;
    else if (user_check(proc, addr, sizeof(uint32_t), 0)) result = -14;
    else if (x[8] == VM_SYS_FUTEX_WAIT) {
        unsigned page = (unsigned)((addr - NM_BASE) / NM_PG);
        uintptr_t phys = user_l3[proc][page] & 0x0000fffffffff000ULL;
        const uint32_t *word = (const uint32_t *)(phys + (addr & (NM_PG - 1)));
        if (x[1] > UINT32_MAX || x[2] > 6000) result = -22;
        else if (__atomic_load_n(word, __ATOMIC_ACQUIRE) != (uint32_t)x[1]) result = -11;
        else if (!x[2]) result = -110;
        else {
            if (futex_add(&futex_queue, thread, proc, addr)) fail("futex wait registration");
            slot->deadline = tick + x[2];
            return FUTEX_WAIT;
        }
    } else {
        unsigned count = 0;
        if (x[1] > VM_THREADS) result = -22;
        else {
            while (count < x[1]) {
                int woken = futex_pop(&futex_queue, proc, addr);
                if (woken < 0) break;
                struct vm_slot *waiter = &sched.thread[woken];
                if (waiter->state != FUTEX_WAIT) fail("futex wait state");
                threads[woken].ctx.c.x[0] = 0;
                enqueue((unsigned)woken);
                if (waiter->state == READY) ipi(waiter->affinity & present_cpus);
                count++;
            }
            futex_wakeups += count;
            result = count;
        }
    }
    x[0] = (uint64_t)result;
    return READY;
}

static int user_string(unsigned p,uint64_t a,char b[VF_PATH]){for(unsigned j=0;j<VF_PATH;j++){if(a>UINT64_MAX-j||user_check(p,a+j,1,0))return -14;user_copy(p,a+j,b+j,1,0);if(!b[j])return 0;}return -36;}
static int launch_string(unsigned p,uint64_t a,char b[VM_ARG_BYTES]){
    for(unsigned j=0;j<VM_ARG_BYTES;j++){if(a>UINT64_MAX-j||user_check(p,a+j,1,0))return -14;user_copy(p,a+j,b+j,1,0);if(!b[j])return 0;}return -7;
}
static int launch_request(unsigned p,uint64_t a,const char *path){
    memset(&launch_data,0,sizeof(launch_data));
    if(!a){launch_data.argc=1;vf_copy(launch_data.argv[0],path);return 0;}
    struct vm_launch req;if(user_check(p,a,sizeof(req),0))return -14;user_copy(p,a,&req,sizeof(req),0);
    if(!req.argc||req.argc>VM_ARG_MAX||req.envc>VM_ARG_MAX)return -7;
    if(req.reserved||(req.flags&~VM_LAUNCH_SUSPENDED))return -22;launch_data.flags=req.flags;
    launch_data.argc=req.argc;launch_data.envc=req.envc;
    for(unsigned j=0;j<req.argc;j++){int rc=launch_string(p,req.argv[j],launch_data.argv[j]);if(rc)return rc;}
    for(unsigned j=0;j<req.envc;j++){int rc=launch_string(p,req.envp[j],launch_data.envp[j]);if(rc)return rc;}
    return 0;
}
static void launch_stack(unsigned i){uint64_t sp;if(vm_launch_stack(stacks[i],sizeof(stacks[i]),threads[i].ctx.c.sp,&launch_data,&sp))fail("launch stack");threads[i].ctx.c.sp=sp;}
static int user_path_mode(unsigned p,uint64_t a,char out[VF_PATH],unsigned follow,unsigned missing){char input[VF_PATH];int rc=user_string(p,a,input);return rc?rc:vf_resolve(&vfs,cwd[p][0]?cwd[p]:"/",input,follow,missing,out);}
static int user_path(unsigned p,uint64_t a,char b[VF_PATH]){return user_path_mode(p,a,b,1,0);}
static int cwd_below(const char *base,const char *path){unsigned n=0;while(base[n]&&base[n]==path[n])n++;return !base[n]&&(!path[n]||path[n]=='/');}
static void stdio_open(unsigned p){vf_copy(cwd[p],"/");memset(&fds[p],0,sizeof(fds[p]));for(unsigned f=0;f<3;f++)if(vf_open(&vfs,&fds[p],"/dev/console",f?VF_WRITE:VF_READ)!=(int)f)fail("stdio");}
static int file_elf(unsigned i,unsigned p,const struct vf_node *v){if(v->type!=VF_REG)return -8;return load_elf(i,p,0,0,i+1,v->data,v->size)?-8:0;}
static int64_t spawn_file(unsigned parent,const char *path,uint64_t output,uint64_t port,unsigned pty,uint64_t request){
    unsigned pp=sched.thread[parent].proc;
    if(!(proc_caps[pp]&VM_CAP_SPAWN))return -13;
    int launch_rc=launch_request(pp,request,path);if(launch_rc)return launch_rc;
    struct vf_fd *redirect=0;if(output!=UINT64_MAX){if(output>=VF_FDS)return -9;redirect=vf_get(&fds[pp],(unsigned)output,pty?VF_READ|VF_WRITE:VF_WRITE);
        if(!redirect||(pty?(!sv_ispty(redirect->node)||sv_pty_side(redirect->node)!=1):(!sv_ispipe(redirect->node)||redirect->flags!=VF_WRITE)))return -9;}
    else if(pty)return -9;
    if(port){
        struct sv_name *name=sv_lookup_name(&services.names,pp,port);
        if(!sv_get_port(&services.names,name))return -3;
        if(!(name->rights&SV_RECEIVE))return -13;
    }
    if(!parent_ok(parent))return -13;
    /* Restrict this first userspace to one outstanding child per parent. */
    for(unsigned j=CHILD_FIRST;j<VM_THREADS;j++)if(life[j].kind&&!life[j].orphan&&life[j].owner==parent)return -16;
    int idx=vf_lookup(&vfs,path);if(idx<0)return idx;
    const struct vf_node *v=&vfs.node[idx];uint8_t perm[NM_PAGES];uint64_t entry;
    if(v->type!=VF_REG)return -8;
    const unsigned char *data=v->data;
    if(disk.inode[idx]){if(txn.failed)return -5;if(v->size>sizeof(disk_elf))return -27;int rc=storage_read(&disk,(unsigned)idx,0,disk_elf,v->size);if(rc)return rc;data=disk_elf;}
    if(nm_elf_plan(data,v->size,perm,&entry))return -8;
    /* A deferred read may have been interrupted by the parent's cancel. */
    if (sched.thread[parent].cancelled) return -4;
    unsigned i,p;for(i=CHILD_FIRST;i<VM_THREADS;i++)if(sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation!=UINT32_MAX)break;
    for(p=PROC_FIRST;p<VM_PROCS;p++)if(!proc_busy[p])break;
    if(i==VM_THREADS||p==VM_PROCS)return -11;if(life_open(&life[i],parent,1))return -11;
    int64_t child_port = port ? sv_port_grant(&services,pp,p,port) : 0;
    if (child_port < 0) { life_close(&life[i]); return child_port; }
    reset_slot(i,p);proc_busy[p]=1;sched.proc[p]=(struct vm_proc){.threads=1};vm_live[p]=1;invalidate_asid(p);
    if(load_elf(i,p,0,0,i+1,data,v->size))fail("file ELF load");launch_stack(i);proc_caps[p]=proc_caps[pp];stdio_open(p);vf_copy(cwd[p],cwd[pp]);if(redirect){if(pty){for(unsigned f=0;f<3;f++){sv_drop(&services,&fds[p].fd[f]);if(sv_pty_dup(&services,redirect,&fds[p].fd[f],f?VF_WRITE:VF_READ))fail("pty redirect");}}else{sv_drop(&services,&fds[p].fd[1]);if(sv_dup_writer(&services,redirect,&fds[p].fd[1]))fail("pipe redirect");}}threads[i].ctx.c.x[0]=(uint64_t)child_port;if(launch_data.flags&VM_LAUNCH_SUSPENDED)sched.thread[i].suspended=1;enqueue(i);return (int64_t)life_handle(&life[i],i);
}
static int64_t pipe_io(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c){
    unsigned p=sched.thread[i].proc;if(a>=VF_FDS)return -9;struct vf_fd *d=vf_get(&fds[p],(unsigned)a,op==42?VF_READ:VF_WRITE);if(!d)return -9;if(!sv_isstream(d->node))return -9;if(c>4096)return -22;unsigned n=(unsigned)c;if(user_check(p,b,n,op==42))return -14;unsigned char tmp[SV_CAP];if(n>SV_CAP)n=SV_CAP;int r;if(op==42){r=sv_stream_read(&services,d->node,tmp,n);if(r>0)user_copy(p,b,tmp,(unsigned)r,1);}else{user_copy(p,b,tmp,n,0);r=sv_stream_write(&services,d->node,tmp,n);}return r;
}
static int64_t port_receive(unsigned i,uint64_t h,uint64_t dest){unsigned p=sched.thread[i].proc;uint64_t value;if(user_check(p,dest,8,1))return -14;int r=sv_port_recv(&services,p,h,&value);if(!r)user_copy(p,dest,&value,8,1);return r;}
static int64_t exception_receive(unsigned i, uint64_t handle, uint64_t dest) {
    unsigned proc = sched.thread[i].proc;
    struct sv_message message;
    if (user_check(proc, dest, sizeof(struct vm_exception), 1)) return -14;
    int result = sv_receive(&services.names, proc, handle, 1, &message);
    if (!result) user_copy(proc, dest, &message.payload.exception, sizeof(struct vm_exception), 1);
    return result;
}

static int exception_set(unsigned parent, uint64_t handle, uint64_t port) {
    int thread = life_decode(life, CHILD_FIRST, VM_THREADS, handle, parent, 1);
    if (thread < 0 || !vm_live[sched.thread[thread].proc]) return -3;
    if (port) {
        struct sv_name *name = sv_lookup_name(&services.names, sched.thread[parent].proc, port);
        if (!sv_get_port(&services.names, name)) return -3;
        if (!(name->rights & SV_RECEIVE)) return -13;
    }
    life[thread].exception_port = port;
    return 0;
}

static void fs_clock_stamp(void) {
    txn.wall_seconds = rtc_mmio ? REG(rtc_mmio) : 0;
}

static int file_stat(unsigned proc, unsigned node, uint64_t dest) {
    if (user_check(proc, dest, sizeof(struct vm_stat), 1)) return -14;
    struct vm_stat info = { .inode = node + 1, .links = 1 };
    if (sv_ispty(node + 1)) {info.mode=0020600;info.size=0;}
    else if (sv_ispipe(node + 1)) {
        struct sv_pipe *pipe = sv_pipe_get(&services, node + 1);
        info.mode = 0010600;
        info.size = pipe->count;
    } else {
        const struct vf_node *entry = &vfs.node[node];
        if (disk.inode[node]) {
            if (txn.failed) return -5;
            struct ex_inode inode;
            int rc = ex_inode_get(&disk.fs, disk.inode[node], &inode);
            if (rc) return rc;
            info = (struct vm_stat){
                .inode = disk.inode[node], .size = inode.size, .blocks = inode.sectors, .mode = inode.mode,
                .links = inode.links, .uid = inode.uid, .gid = inode.gid,
                .atime = inode.atime, .mtime = inode.mtime, .ctime = inode.ctime
            };
        } else {
            info.mode = entry->type == VF_REG ? 0100444 : entry->type == VF_DIR ? 0040555 : 0020666;
            info.size = entry->size;
            if (entry->type == VF_DIR) info.links = 2;
        }
    }
    user_copy(proc, dest, &info, sizeof(info), 1);
    return 0;
}

static int file_open(unsigned proc, const char *path, uint64_t flags) {
    if (flags > 7) return -22;
    int writable = persistent.enabled ? persistent.node : -1;
    if ((flags & VF_WRITE) && txn.enabled && !txn.failed && !md_protected(path)) {
        int node = vf_lookup(&vfs, path);
        if (node >= 0 && disk.inode[node] && vfs.node[node].type == VF_REG && !md_protected_inode(&disk,&vfs,(unsigned)node)) writable = node;
    }
    return vf_open_mode(&vfs, &fds[proc], path, (unsigned)flags, writable);
}

static int file_write(unsigned proc, struct vf_fd *fd, uint64_t src, unsigned count) {
    unsigned node = fd->node - 1;
    struct vf_node *entry = &vfs.node[node];
    uint64_t offset = fd->flags & VF_APPEND ? entry->size : fd->pos;
    int result;
    if (node == (unsigned)persistent.node) {
        if (offset > PERSIST_SIZE || count > PERSIST_SIZE-offset) return -28;
        user_copy(proc, src, disk_io, count, 0);
        result = persist_write(&persistent, &disk, node, (unsigned)offset, disk_io, count);
    } else {
        if (!disk.inode[node] || md_protected_inode(&disk,&vfs,node) || !txn.enabled) return -30;
        if (txn.failed || persistent.failed) return -5;
        user_copy(proc, src, md_io, count, 0);
        fs_clock_stamp();
        result = md_write_range(&txn, &disk, &vfs, &persistent, node, offset, md_io, count);
    }
    if (result) return result;
    fd->pos = offset + count;
    return (int)count;
}

static int file_on_disk(unsigned descriptor_node) {
    return descriptor_node && descriptor_node <= VF_NODES && disk.inode[descriptor_node - 1];
}

/* Mount state transitions run on the filesystem worker, like all descriptor
 * and journal mutations. A failed writer remains fenced until reboot. */
static int fs_mount_control(uint64_t operation) {
    if (operation > VM_DISK_READ_WRITE) return -22;
    if (storage_probe_status) return storage_probe_status;
    if (disk.cache.write_failed || txn.failed || persistent.failed) disk_write_fenced = 1;
    if (operation == VM_DISK_READ_ONLY && disk.mounted && txn.failed) return -5;
    if (operation == VM_DISK_UNMOUNT) {
        if (!disk.mounted) return -19;
        for(unsigned proc=0;proc<VM_PROCS;proc++)if(vm_live[proc]&&cwd_below("/disk",cwd[proc]))return -16;
        for (unsigned proc = 0; proc < VM_PROCS; proc++)
            for (unsigned fd = 0; fd < VF_FDS; fd++)
                if (file_on_disk(fds[proc].fd[fd].node)) return -16;
    }
    if (operation != VM_DISK_READ_WRITE && disk.mounted) {
        int result = persistent.enabled ? persist_sync(&persistent, &disk) : 0;
        txn.enabled = 0;
        persistent.enabled = 0;
        if (result) return md_fence(&txn, &persistent, result);
        if (operation == VM_DISK_UNMOUNT) {
            storage_drop_view(&disk, &vfs);
            for (unsigned i = 0; i < BC_SLOTS; i++) {
                if (disk.cache.line[i].refs || disk.cache.line[i].dirty)
                    fail("pinned cache during unmount");
                disk.cache.line[i].valid = 0;
            }
        }
        return 0;
    }
    if (operation == VM_DISK_READ_WRITE && disk_write_fenced) return -30;
    unsigned already_mounted = disk.mounted;
    if (!already_mounted) {
        int result = storage_mount(&disk, &vfs);
        if (result) return result;
    }
    if (operation == VM_DISK_READ_ONLY) {
        /* Only the fresh clean read-only mount may clear view errors. The
         * per-device write fence survives unmount and stays set until reboot. */
        txn.failed = 0;
        persistent.failed = 0;
        return 0;
    }
    if (txn.enabled) return 0;
    int result = persist_enable(&persistent, &disk, &vfs);
    if (!result) result = tx_enable(&txn, &disk, &persistent);
    if (result) {
        persistent.enabled = 0;
        if (!already_mounted) storage_drop_view(&disk, &vfs);
    }
    return result;
}

static int64_t file_syscall(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c){
    unsigned p=sched.thread[i].proc;struct vf_table *t=&fds[p];char path[VF_PATH];
    if (op == VM_SYS_MOUNT_DISK) return (proc_caps[p]&VM_CAP_MOUNT)&&(proc_caps[p]&VM_CAP_DISK_WRITE)?fs_mount_control(a):-13;
    if(!(proc_caps[p]&VM_CAP_DISK_WRITE)){
        if((op>=52&&op<=59)||op==VM_SYS_LINK||op==VM_SYS_SYMLINK||op==50)return -13;
        if(op==43||op==51||op==VM_SYS_FDATASYNC){
            if(a<VF_FDS){unsigned node=t->fd[a].node;if(node&&node<=VF_NODES&&disk.inode[node-1])return -13;}
        }
        if(op==40&&(b&(VF_WRITE|VM_O_APPEND)))return -13; /* deliberately coarse: existing stdio and pipes still work */
    }
    if(op==VM_SYS_TTY_GETATTR||op==VM_SYS_TTY_SETATTR){
        if(a>=VF_FDS)return -9;struct vf_fd *fd=vf_get(t,(unsigned)a,0);if(!fd)return -9;
        struct vm_termios attr;if(user_check(p,b,sizeof(attr),op==VM_SYS_TTY_GETATTR))return -14;
        if(op==VM_SYS_TTY_GETATTR){int rc=sv_tty_getattr(&services,fd->node,&attr);if(!rc)user_copy(p,b,&attr,sizeof(attr),1);return rc;}
        user_copy(p,b,&attr,sizeof(attr),0);return sv_tty_setattr(&services,fd->node,&attr);
    }
    if(op>=VM_SYS_ISATTY&&op<=VM_SYS_TTY_SETSIZE){
        if(a>=VF_FDS)return -9;struct vf_fd *fd=vf_get(t,(unsigned)a,0);if(!fd)return -9;
        unsigned con=fd->node<=VF_NODES&&vfs.node[fd->node-1].type==VF_CON;
        if(!con&&!sv_ispty(fd->node))return -25;if(op==VM_SYS_ISATTY)return 1;
        struct vm_winsize size={24,80,0,0};if(user_check(p,b,sizeof(size),op==VM_SYS_TTY_GETSIZE))return -14;
        if(op==VM_SYS_TTY_GETSIZE){int rc=con?0:sv_tty_getsize(&services,fd->node,&size);if(!rc)user_copy(p,b,&size,sizeof(size),1);return rc;}
        if(con)return -25;user_copy(p,b,&size,sizeof(size),0);return sv_tty_setsize(&services,fd->node,&size);
    }
    if(op==VM_SYS_CHDIR){int rc=user_path(p,a,path);if(rc)return rc;int n=vf_lookup(&vfs,path);if(n<0)return n;if(txn.failed&&disk.inode[n])return -5;if(vfs.node[n].type!=VF_DIR)return -20;vf_copy(cwd[p],path);return 0;}
    if(op==VM_SYS_GETCWD){unsigned n=vf_len(cwd[p])+1;if(b<n)return -34;if(user_check(p,a,n,1))return -14;user_copy(p,a,cwd[p],n,1);return n;}
    if(op==VM_SYS_SYMLINK){char target[VF_PATH];int rc=user_string(p,a,target);if(rc)return rc;rc=user_path_mode(p,b,path,0,1);if(rc)return rc;fs_clock_stamp();return md_operation(&txn,&disk,&vfs,&persistent,MD_SYMLINK,path,0,(const unsigned char*)target,vf_len(target));}
    if(op==VM_SYS_READLINK){int rc=user_path_mode(p,a,path,0,0);if(rc)return rc;int n=vf_lookup(&vfs,path);if(n<0)return n;if(txn.failed&&disk.inode[n])return -5;if(vfs.node[n].type!=VF_LNK)return -22;unsigned len=vf_len(vfs.node[n].link);if(c<len)len=(unsigned)c;if(user_check(p,b,len,1))return -14;user_copy(p,b,vfs.node[n].link,len,1);return len;}
    if (op == VM_SYS_STAT || op == VM_SYS_LSTAT) {
        int result = user_path_mode(p, a, path, op==VM_SYS_STAT, 0);
        if (result) return result;
        int node = vf_lookup(&vfs, path);
        return node < 0 ? node : file_stat(p, (unsigned)node, b);
    }
    if (op == VM_SYS_FSTAT) {
        if (a >= VF_FDS) return -9;
        struct vf_fd *fd = vf_get(t, (unsigned)a, 0);
        return fd ? file_stat(p, fd->node - 1, b) : -9;
    }
    if (op == VM_SYS_FDATASYNC) op = 51;
    if((op>=52&&op<=59)||op==VM_SYS_LINK){
        int rc=user_path_mode(p,a,path,op==56||op==58||op==59,op==52||op==53);if(rc)return rc;char other[VF_PATH]={0};unsigned kind=op==VM_SYS_LINK?MD_LINK:(unsigned)(op-52),len=0;int idx=vf_lookup(&vfs,path);
        int alias=-1;
        if(op==54||op==55||op==58){
            if(idx<0)return idx;
            if(op==55)for(unsigned q=0;q<VM_PROCS;q++)if(vm_live[q]&&cwd_below(path,cwd[q]))return -16;
            if(op==54&&disk.inode[idx]&&vfs.node[idx].type==VF_REG)
                for(unsigned n=0;n<vfs.count;n++)if(n!=(unsigned)idx&&disk.inode[n]==disk.inode[idx]){alias=(int)n;break;}
            if(alias<0)for(unsigned q=0;q<VM_PROCS;q++)for(unsigned f=0;f<VF_FDS;f++){
                unsigned n=fds[q].fd[f].node;if(n==(unsigned)idx+1)return -16;
                if(op==58&&n&&n<=VF_NODES&&disk.inode[idx]&&disk.inode[n-1]==disk.inode[idx])return -16;
            }
        }
        if(op==52||op==58){if(c>MD_LIMIT)return -22;len=(unsigned)c;if(len&&user_check(p,b,len,0))return -14;user_copy(p,b,md_io,len,0);}
        if(op==56||op==57||op==VM_SYS_LINK){rc=user_path_mode(p,b,other,0,1);if(rc)return rc;}
        if(op==56||op==59){
            if(idx<0)return idx;if(vfs.node[idx].type!=VF_REG||!disk.inode[idx])return -22;
            fs_clock_stamp();
            if(op==59)return md_resize(&txn,&disk,&vfs,&persistent,(unsigned)idx,b);
            if(vfs.node[idx].size>MD_LIMIT)return md_copy_stream(&txn,&disk,&vfs,&persistent,(unsigned)idx,other,md_io);
            len=(unsigned)vfs.node[idx].size;if(len&&(rc=storage_read(&disk,(unsigned)idx,0,md_io,len)))return rc;
        }
        fs_clock_stamp();
        rc=md_operation(&txn,&disk,&vfs,&persistent,kind,path,other,md_io,len);
        if(!rc&&alias>=0){ /* surviving link: preserve open descriptor offsets */
            for(unsigned q=0;q<VM_PROCS;q++)for(unsigned f=0;f<VF_FDS;f++)
                if(fds[q].fd[f].node==(unsigned)idx+1)fds[q].fd[f].node=(unsigned)alias+1;
        }
        return rc;
    }
    if(a<VF_FDS&&sv_isstream(t->fd[a].node)){
        if(op==41){sv_drop(&services,&t->fd[a]);return 0;}
        if(op==42||op==43)return pipe_io(i,op,a,b,c);
        if(op==44)return -29;if(op==45)return -20;if(op==51)return -22;
    }
    if(txn.failed&&op>=42&&op<=45&&a<VF_FDS&&file_on_disk(t->fd[a].node))return -5;
    if(op==40||op==46){int r=user_path(p,a,path);if(r)return r;
        if(txn.failed){int n=vf_lookup(&vfs,path);if(n>=0&&disk.inode[n])return -5;}
        if(op==46)return spawn_file(i,path,UINT64_MAX,0,0,0);return file_open(p,path,b);}
    if(op==47){if(a>=VM_THREADS)return -1;return sched.thread[a].state;}
    if(op==48)return (uint64_t)vp_free_count(&pool)*VP_SIZE;
    if(op==49){if(a==0)return disk.mounted;if(a==1)return disk.cache.dev.sectors;if(!disk.mounted)return -19;switch(a){case 2:return disk.fs.bs;case 3:return disk.fs.blocks;case 4:return disk.cache.hits;case 5:return disk.cache.misses;case 6:return disk.fs.part.kind;case 7:return disk.fs.free_blocks;case 8:return persistent.enabled;case 9:return persistent.writes;case 10:return persistent.flushes;case 11:return persistent.failed;case 12:return txn.enabled;case 13:return txn.commits;default:return -22;}}
    if(op==50)return persist_sync(&persistent,&disk);
    if(a>=VF_FDS)return -9;unsigned f=(unsigned)a;
    if(op==41)return vf_close(t,f);
    if(op==51){struct vf_fd *d=vf_get(t,f,0);if(!d)return -9;if(d->node-1==(unsigned)persistent.node)return persist_sync(&persistent,&disk);
        if(!disk.inode[d->node-1]||vfs.node[d->node-1].type!=VF_REG)return -30;
        if(txn.failed||persistent.failed)return -5;
        int result=txn.enabled?tx_flush(&disk):0;
        return result?md_fence(&txn,&persistent,result):0;}
    if(op==44){if(c>2)return -22;struct vf_fd *d=vf_get(t,f,0);if(!d)return -9;
        if(file_on_disk(d->node)&&d->node-1!=(unsigned)persistent.node&&vfs.node[d->node-1].type==VF_REG)
            return vf_seek_limit(&vfs,t,f,(int64_t)b,(unsigned)c,ex_size_limit(&disk.fs));
        return vf_seek(&vfs,t,f,(int64_t)b,(unsigned)c);}
    struct vf_fd *d=vf_get(t,f,op==43?VF_WRITE:VF_READ);if(!d)return -9;
    const struct vf_node *v=&vfs.node[d->node-1];if(c>4096&&!(op==43&&v->type==VF_REG&&disk.inode[d->node-1]&&d->node-1!=(unsigned)persistent.node&&c<=MD_LIMIT))return -22;unsigned n=(unsigned)c;
    if(op==45){if(v->type!=VF_DIR)return -20;unsigned next;const char *name;int len=vf_next(&vfs,d,&next,&name);if(!len)return 0;if(n<(unsigned)len+1)return -34;if(user_check(p,b,(unsigned)len+1,1))return -14;user_copy(p,b,(void*)name,(unsigned)len+1,1);d->pos=next;return len;}
    if(op!=42&&op!=43)return -38;
    if(user_check(p,b,n,op==42))return -14;if(!n)return 0;
    if(v->type==VF_DIR)return -21;
    if(v->type==VF_NULL)return op==43?n:0;
    if(v->type==VF_REG){if(op==43)return file_write(p,d,b,n);n=vf_available(v,d,n);if(!n)return 0;if(disk.inode[d->node-1]){int r=storage_read(&disk,d->node-1,d->pos,disk_io,n);if(r)return r;user_copy(p,b,disk_io,n,1);}else user_copy(p,b,(void *)(v->data+d->pos),n,1);d->pos+=n;return n;}
    if(v->type!=VF_CON)return -19;
    /* PL011 polled, bounded, and nonblocking. No wait while scheduler locked. */
    unsigned done=0;for(;done<n;done++){unsigned char ch;if(op==42){if(REG(UART+0x18)&(1u<<4))break;ch=(unsigned char)REG(UART);user_copy(p,b+done,&ch,1,1);}else{user_copy(p,b+done,&ch,1,0);if(ch=='\n')putc('\r');putc((char)ch);}}
    return done?(int64_t)done:-11;
}
static void finish_task(unsigned thread) {
    unsigned proc = sched.thread[thread].proc;
    drop_timer(thread);
    futex_remove(&futex_queue, thread);
    if (phase == 2) {
        if (thread >= CHILD_FIRST && life[thread].kind == 1) {
            unsigned parent = life[thread].owner;
            sched.thread[parent].child_event = 1;
            if (sched.thread[thread].state == FAULT && life[thread].exception_port) {
                struct thread *fault = &threads[thread];
                unsigned ec = (unsigned)((fault->esr >> 26) & 63);
                struct vm_exception event = {
                    .child = life_handle(&life[thread], thread),
                    .esr = fault->esr,
                    .far = (ec == 0x20 || ec == 0x24) && !(fault->esr & (1u << 10)) ? fault->far : 0,
                    .pc = fault->ctx.c.pc,
                };
                /* Delivery is best effort. A full or stale port never stalls
                 * fault cleanup or consumes a queued user message. */
                sv_notify_exception(&services.names, sched.thread[parent].proc,
                                    life[thread].exception_port, event);
            }
        }
        if (thread) {
            for (unsigned i = CHILD_FIRST; i < VM_THREADS; i++) {
                if (life[i].kind != 1 || life[i].owner != thread) continue;
                life[i].owner = 0;
                life[i].orphan = 1;
                life[i].exception_port = 0;
                adopted_tasks++;
                if (sched.thread[i].state == DONE || sched.thread[i].state == FAULT)
                    sched.thread[0].child_event = 1;
            }
        }
    }
    if (!vm_live[proc]) fail("task live count");
    if (thread >= TEST_THREADS || phase == 2) clear_stack(thread);
    if (!--vm_live[proc]) {
        reap_arena(proc);
        if (phase == 2) {
            vn_close_owner(&network,proc);display_release(proc);
            if (fs_active) fs_pending_close |= UINT32_C(1) << proc;
            else sv_proc_close(&services, &fds[proc], proc);
        }
    }
}

/* The parent requests termination by generation-tagged child handle.
 * Running children stop at the next trap. A filesystem worker keeps its
 * target alive until the transaction returns and all DMA buffers are safe. */
static void cancel_slot(unsigned thread, unsigned signal) {
    struct vm_slot *slot = &sched.thread[thread];
    if (slot->state == DONE || slot->state == FAULT || slot->cancelled) return;
    slot->cancelled = signal;
    if (slot->state == FUTEX_WAIT) futex_remove(&futex_queue, thread);
    slot->suspended = 0;
    if (slot->state == RUNNING) ipi(1u << slot->owner);
    else if (slot->state != READY && slot->state != IO_WAIT) enqueue(thread);
#ifdef VM_IO_CANCEL_TEST
    if (cancel_test_thread == (int)thread && fs_current_thread == (int)thread) {
        vio_lock();
        vio_test_defer_notify = 0;
        VREG(0x50) = 0;
        vio_unlock();
    }
#endif
}

static int cancel_child(unsigned parent, uint64_t handle, unsigned signal) {
    if (signal != VM_SIGKILL && signal != VM_SIGINT && signal != VM_SIGTERM) return -22;
    int thread = life_decode(life, CHILD_FIRST, VM_THREADS, handle, parent, 1);
    if (thread < 0 || sched.thread[thread].state == DONE || sched.thread[thread].state == FAULT)
        return -3;
    cancel_slot((unsigned)thread, signal);
    return 0;
}

/* Once init exits, stop any remaining descendants in reparenting order.
 * An active storage operation finishes before releasing its process. */
static int shutdown_waiters(void) {
    int pending = 0;
    for (unsigned i = CHILD_FIRST; i < VM_THREADS; i++) {
        if (life[i].kind != 1) continue;
        pending = 1;
        if (life[i].owner != 0) continue;
        life[i].orphan = 1;
        cancel_slot(i, VM_SIGKILL);
    }
    if (pending) reap_orphans();
    return pending;
}

static int child_control(unsigned parent, uint64_t handle, uint64_t operation) {
    int id = life_decode(life, CHILD_FIRST, VM_THREADS, handle, parent, 1);
    if (id < 0) return -3;
    struct vm_slot *slot = &sched.thread[id];
    if (slot->state == DONE || slot->state == FAULT || slot->cancelled) return -3;
    if (operation == VM_CHILD_SUSPENDED) return (int)slot->suspended;
    if (operation == VM_CHILD_SUSPEND) {
        if (vm_suspend(&sched, (unsigned)id)) return -3;
        if (slot->owner >= 0) ipi(1u << slot->owner);
    } else if (operation == VM_CHILD_RESUME) {
        if (vm_resume(&sched, (unsigned)id)) return -3;
        if (slot->state == READY) ipi(slot->affinity & present_cpus);
    } else return -22;
    return 0;
}

#ifdef VM_IO_CANCEL_TEST
static int io_cancel_test_control(unsigned self, uint64_t op, uint64_t handle) {
    if (!op) {
        if (cancel_test_thread >= 0 || !disk.mounted || self < CHILD_FIRST) return -22;
        cancel_test_thread = (int)self;
        return 0;
    }
    int child = life_decode(life, CHILD_FIRST, VM_THREADS, handle, self, 1);
    if (op != 1 || child < 0) return -22;
    if (cancel_test_thread != child) return 0;
    /* CPU 0 drops the scheduler lock only after publishing the BIO. */
    return fs_current_thread == child && vio_test_defer_notify;
}
#endif

static int clock_read(unsigned proc, uint64_t clock, uint64_t dest) {
    struct vm_time value = {0};
    if (clock == VM_CLOCK_MONOTONIC)
        value = vm_time_from_ticks(now() - epoch, (uint32_t)frequency, 0);
    else if (clock == VM_CLOCK_REALTIME) {
        if (!rtc_mmio) return -19;
        value.seconds = REG(rtc_mmio); /* PL031's Unix second counter. */
    } else return -22;
    if (user_check(proc, dest, sizeof(value), 1)) return -14;
    user_copy(proc, dest, &value, sizeof(value), 1);
    return 0;
}

static uint64_t idle_interval(void) {
    uint64_t current = now(), interval = quantum;
    for (unsigned i = 0; i < VM_THREADS; i++) {
        const struct vm_slot *slot = &sched.thread[i];
        if (slot->state != NANO_SLEEP) continue;
        uint64_t deadline = timers[i]->deadline;
        if (deadline <= current) return 1;
        uint64_t remaining = deadline - current;
        if (remaining < interval) interval = remaining;
    }
    return interval;
}

static int64_t port_copy_send(unsigned thread, uint64_t name, uint64_t target) {
    int peer;
    if (target) peer = life_decode(life, CHILD_FIRST, VM_THREADS, target, thread, 1);
    else peer = thread >= CHILD_FIRST && life[thread].kind == 1 ? (int)life[thread].owner : -1;
    if (peer < 0) return -3;
    unsigned process = sched.thread[peer].proc;
    if (!vm_live[process]) return -3;
    return sv_grant_right(&services.names, sched.thread[thread].proc, process, name, SV_SEND);
}

/* Share resident anonymous frames with a stopped direct child. The receiver
 * cannot upgrade the granted permissions; frame references keep data alive
 * even when the sender unmaps or exits. Not a general named SHM namespace. */
static int share_child(unsigned parent,uint64_t handle,uint64_t request){
    unsigned pp=sched.thread[parent].proc;struct vm_share r;if(user_check(pp,request,sizeof(r),0))return -14;user_copy(pp,request,&r,sizeof(r),0);
    int id=life_decode(life,CHILD_FIRST,VM_THREADS,handle,parent,1);if(id<0)return -3;struct vm_slot *slot=&sched.thread[id];if(slot->state!=SUSPENDED||slot->owner!=-1||slot->cancelled)return -16;
    unsigned cp=slot->proc,src,dst,n,count;if(r.reserved||!vp_perm(r.protection)||vp_range(r.source,r.length,&src,&n)||vp_range(r.destination,r.length,&dst,&count))return -22;
    for(unsigned j=0;j<n;j++){struct vp_slot *v=&arena[pp][src+j];if(arena[cp][dst+j].perm)return -17;if(!v->frame||v->cow||(r.protection&~v->perm))return -13;}
    for(unsigned j=0;j<n;j++)if(vp_ref(&pool,arena[pp][src+j].frame)){while(j)frame_drop(arena[pp][src+--j].frame);return -12;}
    for(unsigned j=0;j<n;j++){struct vp_slot *v=&arena[pp][src+j];arena[cp][dst+j]=(struct vp_slot){.frame=v->frame,.perm=(unsigned char)r.protection,.max_perm=(unsigned char)r.protection};replace_page(cp,dst+j,slot_desc(&arena[cp][dst+j]));}return 0;
}
static int64_t display_syscall(unsigned p,unsigned op,uint64_t a){
    if(!(proc_caps[p]&VM_CAP_DISPLAY))return -13;display_poll();if(!graphics.ready||graphics.failed)return -19;
    if(op==VM_SYS_DISPLAY_OPEN){if(user_check(p,a,sizeof(struct vm_display_info),1))return -14;if(display_owner&&display_owner!=p+1)return -16;if(!display_owner){if(graphics.present_stage||graphics.pending)return -11;graphics.present_ack=0;memset(framebuffer,0,sizeof(framebuffer));input_events.head=input_events.count=0;display_owner=p+1;}struct vm_display_info info={VG_WIDTH,VG_HEIGHT,VG_WIDTH*4,VM_PIX_XRGB8888};user_copy(p,a,&info,sizeof(info),1);return 0;}
    if(display_owner!=p+1)return -13;
    if(op==VM_SYS_DISPLAY_CLOSE){display_release(p);return 0;}
    if(op==VM_SYS_DISPLAY_PRESENT)return vg_present(&graphics);
    if(op==VM_SYS_INPUT_INFO){if(user_check(p,a,sizeof(struct vm_input_info),1))return -14;struct vm_input_info info={0,input_events.dropped};for(unsigned i=0;i<2;i++)if(input_devices[i].dma&&!input_devices[i].failed)info.devices++;user_copy(p,a,&info,sizeof(info),1);return 0;}
    if(op==VM_SYS_INPUT_READ){if(user_check(p,a,sizeof(struct vm_input_event),1))return -14;struct vm_input_event e;int rc=vi_get(&input_events,&e);if(!rc)user_copy(p,a,&e,sizeof(e),1);return rc;}
    if(op==VM_SYS_DISPLAY_BLIT){if(graphics.present_stage||graphics.pending||graphics.present_ack)return -11;struct vm_display_blit r;if(user_check(p,a,sizeof(r),0))return -14;user_copy(p,a,&r,sizeof(r),0);if(!vg_blit_valid(&r)||((uint64_t)r.width*r.height*4)>65536)return -22;
        for(unsigned y=0;y<r.height;y++)if(user_check(p,r.pixels+(uint64_t)y*r.stride,r.width*4,0))return -14;
        for(unsigned y=0;y<r.height;y++)user_copy(p,r.pixels+(uint64_t)y*r.stride,&framebuffer[(r.y+y)*VG_WIDTH+r.x],r.width*4,0);return 0;}
    return -38;
}
static enum vm_state user_svc(unsigned i,uint64_t tick){
    struct vm_slot *s=&sched.thread[i];uint64_t *x=threads[i].ctx.c.x,a=x[0];
    switch(x[8]){
        case 0: s->status=(int)(a&255);return DONE;
        case 2:x[0]=s->proc+1;break;
        case 6:if(!a||a>6000)x[0]=(uint64_t)-22;else{s->deadline=tick+a;return SLEEP;}break;
        case 32:{int64_t rc=collect_child(i,a,1);if(rc==-11){life[i].waiting=a;s->wait_port=1;return JOIN_WAIT;}x[0]=(uint64_t)rc;break;}
        case 60:{unsigned f[2];if(user_check(s->proc,a,sizeof(f),1)){x[0]=(uint64_t)-14;break;}int r=sv_pipe_new(&services,&fds[s->proc],f);if(!r)user_copy(s->proc,a,f,sizeof(f),1);x[0]=(uint64_t)r;break;}
        case 61:case VM_SYS_SPAWN_PTY:{char path[VF_PATH];int r=user_path(s->proc,a,path);x[0]=(uint64_t)(r?r:spawn_file(i,path,x[1],x[8]==VM_SYS_SPAWN_PTY?0:x[2],x[8]==VM_SYS_SPAWN_PTY,0));break;}
        case VM_SYS_SPAWN_ARGS:{char path[VF_PATH];int r=user_path(s->proc,a,path);x[0]=(uint64_t)(r?r:spawn_file(i,path,x[2],0,x[2]!=UINT64_MAX,x[1]));break;}
        case VM_SYS_GETRANDOM:{
            if(!(proc_caps[s->proc]&VM_CAP_ENTROPY)){x[0]=(uint64_t)-13;break;}
            if(x[1]>VRNG_BUFFER){x[0]=(uint64_t)-22;break;}
            if(user_check(s->proc,a,(unsigned)x[1],1)){x[0]=(uint64_t)-14;break;}
            unsigned char random[VRNG_BUFFER];int r=vrng_nonblock(&entropy,random,(unsigned)x[1]);if(r>0)user_copy(s->proc,a,random,(unsigned)r,1);memset(random,0,sizeof(random));x[0]=(uint64_t)(int64_t)r;break;
        }
        case VM_SYS_SHARE_CHILD:x[0]=(uint64_t)(int64_t)share_child(i,a,x[1]);break;
        case VM_SYS_DISPLAY_OPEN:case VM_SYS_DISPLAY_BLIT:case VM_SYS_DISPLAY_PRESENT:case VM_SYS_DISPLAY_CLOSE:case VM_SYS_INPUT_READ:case VM_SYS_INPUT_INFO:x[0]=(uint64_t)display_syscall(s->proc,(unsigned)x[8],a);break;
        case VM_SYS_CAPS:x[0]=proc_caps[s->proc];break;
        case VM_SYS_RESTRICT:if(a&~VM_CAP_ALL||a&~proc_caps[s->proc])x[0]=(uint64_t)-13;else{if(!(a&VM_CAP_NETWORK))vn_close_owner(&network,s->proc);if(!(a&VM_CAP_DISPLAY))display_release(s->proc);proc_caps[s->proc]=(unsigned)a;x[0]=0;}break;
        case VM_SYS_NET_INFO:case VM_SYS_UDP_BIND:case VM_SYS_UDP_CLOSE:case VM_SYS_UDP_SEND:case VM_SYS_UDP_RECV:{
            unsigned p=s->proc;int64_t r=-19;
            if(!(proc_caps[p]&VM_CAP_NETWORK)){x[0]=(uint64_t)-13;break;}
            if(!netdev.queue||netdev.failed){x[0]=(uint64_t)r;break;}vnet_poll(&netdev,&network);if(netdev.failed){x[0]=(uint64_t)-5;break;}
            if(x[8]==VM_SYS_NET_INFO){if(user_check(p,a,sizeof(network.info),1))r=-14;else{user_copy(p,a,&network.info,sizeof(network.info),1);r=0;}}
            else if(x[8]==VM_SYS_UDP_BIND)r=a>65535?-22:vn_bind(&network,p,(unsigned)a);
            else if(x[8]==VM_SYS_UDP_CLOSE)r=vn_close(&network,p,a);
            else{struct vm_udp_packet packet;if(user_check(p,x[1],sizeof(packet),x[8]==VM_SYS_UDP_RECV))r=-14;
                else if(x[8]==VM_SYS_UDP_SEND){user_copy(p,x[1],&packet,sizeof(packet),0);r=vn_udp_send(&network,p,a,&packet);}
                else{r=vn_udp_recv(&network,p,a,&packet);if(r>=0)user_copy(p,x[1],&packet,sizeof(packet),1);}}
            x[0]=(uint64_t)r;break;
        }
        case VM_SYS_PTY_OPEN:{unsigned f[2];if(user_check(s->proc,a,sizeof(f),1)){x[0]=(uint64_t)-14;break;}int r=sv_pty_new(&services,&fds[s->proc],f);if(!r)user_copy(s->proc,a,f,sizeof(f),1);x[0]=(uint64_t)r;break;}
        case 62:x[0]=(uint64_t)sv_port_new(&services,s->proc);break;
        case 63:x[0]=(uint64_t)sv_port_send(&services,s->proc,a,x[1]);break;
        case 64:{if(x[2]>6000){x[0]=(uint64_t)-22;break;}int64_t r=port_receive(i,a,x[1]);if(r==-11&&x[2]){s->deadline=tick+x[2];services.port_waits++;return PORT_WAIT;}x[0]=(uint64_t)r;break;}
        case 65:x[0]=(uint64_t)sv_port_destroy(&services,s->proc,a);break;
        case 66:x[0]=a==0?services.pipe_waits:a==1?services.port_waits:0;break;
        case VM_SYS_KILL_CHILD:x[0]=(uint64_t)(int64_t)cancel_child(i,a,VM_SIGKILL);break;
        case VM_SYS_CHILD_CONTROL:x[0]=(uint64_t)(int64_t)child_control(i,a,x[1]);break;
        case VM_SYS_SIGNAL_CHILD:
            x[0]=(uint64_t)(int64_t)(x[1] > UINT32_MAX ? -22 : cancel_child(i,a,(unsigned)x[1]));
            break;
        case VM_SYS_CLOCK_GET:x[0]=(uint64_t)(int64_t)clock_read(s->proc,a,x[1]);break;
        case VM_SYS_PORT_COPY_SEND:x[0]=(uint64_t)port_copy_send(i,a,x[1]);break;
        case VM_SYS_PORT_DEAD_NAME:x[0]=(uint64_t)sv_consume_dead(&services.names,s->proc);break;
        case VM_SYS_EXCEPTION_SET:x[0]=(uint64_t)(int64_t)exception_set(i,a,x[1]);break;
        case VM_SYS_EXCEPTION_RECEIVE:{
            if(x[2]>6000){x[0]=(uint64_t)-22;break;}
            int64_t rc=exception_receive(i,a,x[1]);
            if(rc==-11&&x[2]){s->deadline=tick+x[2];return PORT_WAIT;}
            x[0]=(uint64_t)rc;
            break;
        }
        case VM_SYS_CHILD_EVENT:
            if (a > 6000) x[0] = (uint64_t)-22;
            else if (s->child_event) { s->child_event = 0; x[0] = VM_SIGCHLD; }
            else if (a) { s->deadline = tick + a; return CHILD_EVENT_WAIT; }
            else x[0] = (uint64_t)-11;
            break;
        case VM_SYS_NANOSLEEP:{
            uint64_t deadline;
            int rc = vm_sleep_deadline(now(), (uint32_t)frequency, a, &deadline);
            if (!rc && a) {
                struct vm_soft_timer *timer = zone_alloc(&timer_zone);
                if (timer) { timer->deadline = deadline; timers[i] = timer; return NANO_SLEEP; }
                rc = -12;
            }
            x[0] = (uint64_t)(int64_t)rc;
            break;
        }
#ifdef VM_IO_CANCEL_TEST
        case 68:x[0]=(uint64_t)(int64_t)io_cancel_test_control(i,a,x[1]);break;
#endif
        case 42:case 43:{int64_t r=file_syscall(i,x[8],a,x[1],x[2]);if(r==-11&&a<VF_FDS&&sv_isstream(fds[s->proc].fd[a].node)){services.pipe_waits++;return PIPE_WAIT;}x[0]=(uint64_t)r;break;}
        case 40:case 41:case 44:case 45:case 46:case 47:case 48:case 49:case 50:case 51:case 52:case 53:case 54:case 55:case 56:case 57:case 58:case 59:case VM_SYS_STAT:case VM_SYS_FSTAT:case VM_SYS_FDATASYNC:case VM_SYS_MOUNT_DISK:case VM_SYS_LINK:case VM_SYS_SYMLINK:case VM_SYS_READLINK:case VM_SYS_LSTAT:case VM_SYS_CHDIR:case VM_SYS_GETCWD:case VM_SYS_ISATTY:case VM_SYS_TTY_GETSIZE:case VM_SYS_TTY_SETSIZE:case VM_SYS_TTY_GETATTR:case VM_SYS_TTY_SETATTR:x[0]=(uint64_t)file_syscall(i,x[8],a,x[1],x[2]);break;
        default:x[0]=(uint64_t)-38;break;
    }return READY;
}
static int fs_queued_op(uint64_t op) {
    return (op >= 40 && op <= 46) || (op >= 49 && op <= 61) ||
           (op >= VM_SYS_STAT && op <= VM_SYS_TTY_SETSIZE) || op==VM_SYS_SPAWN_ARGS || op==VM_SYS_TTY_GETATTR || op==VM_SYS_TTY_SETATTR;
}

static enum vm_state queue_fs_svc(unsigned thread) {
    if (vm_wait_add(&fs_waiters, thread)) fail("filesystem wait queue");
    ipi(1);
    return IO_WAIT;
}

/* Only CPU 0 drains this queue. The original EL0 caller has surrendered
 * scheduler ownership. Its saved registers and address space remain live. */
static void fs_worker(void) {
    int thread = vm_wait_pop(&fs_waiters);
    if (thread < 0) return;
    struct vm_slot *slot = &sched.thread[thread];
    if (slot->state != IO_WAIT || slot->owner != -1) fail("filesystem waiter ownership");
    enum vm_state state = DONE;
    if (!slot->cancelled) {
        fs_active = 1;
#ifdef VM_IO_CANCEL_TEST
        fs_current_thread = thread;
        if (cancel_test_thread == thread && threads[thread].ctx.c.x[8] == 42)
            vio_test_defer_notify = 1;
#endif
        state = user_svc((unsigned)thread, ticks());
#ifdef VM_IO_CANCEL_TEST
        vio_test_defer_notify = 0;
        fs_current_thread = -1;
#endif
        fs_active = 0;
    }
    while (fs_pending_close) {
        unsigned proc = (unsigned)__builtin_ctz(fs_pending_close);
        sv_proc_close(&services, &fds[proc], proc);
        fs_pending_close &= ~(UINT32_C(1) << proc);
    }
    fs_completed++;
    if (slot->cancelled) {
        slot->status = 128 + (int)slot->cancelled;
        slot->state = DONE;
        finish_task((unsigned)thread);
    } else if (state == READY) enqueue((unsigned)thread);
    else if (state == PIPE_WAIT) slot->state = state;
    else fail("unexpected filesystem result");
}

static enum vm_state svc(unsigned i,unsigned cpu,uint64_t tick){
    uint64_t op = threads[i].ctx.c.x[8];
    if (op == VM_SYS_FUTEX_WAIT || op == VM_SYS_FUTEX_WAKE) return futex_svc(i, tick);
    /* Native VM operations must work in both the regression and production
     * EL0 phases. All enter here under the scheduler lock, after switching
     * to the kernel page tables. Never defer these to the filesystem worker. */
    if(op==VM_SYS_MAP_ANY&&phase==2){
        unsigned proc=sched.thread[i].proc;uint64_t *x=threads[i].ctx.c.x,len=x[0],prot=x[1];
        x[0]=(uint64_t)-22;
        if(len&&len<=VP_SLOTS*VP_SIZE&&!(len&(VP_SIZE-1))&&vp_perm(prot)){
            unsigned need=(unsigned)(len/VP_SIZE),run=0;x[0]=(uint64_t)-12;
            for(unsigned j=0;j<VP_SLOTS;j++){run=arena[proc][j].perm?0:run+1;if(run==need){uint64_t addr=VP_BASE+(uint64_t)(j+1-need)*VP_SIZE;if(!map_anon(proc,addr,len,prot))x[0]=addr;break;}}
        }return READY;
    }
    if (op == VM_SYS_MAP_ANON || op == VM_SYS_UNMAP || op == VM_SYS_PROTECT) {
        unsigned proc = sched.thread[i].proc;
        uint64_t *x = threads[i].ctx.c.x;
        int rc = op == VM_SYS_MAP_ANON ? map_anon(proc, x[0], x[1], x[2])
            : map_change(proc, x[0], x[1], x[2], op == VM_SYS_UNMAP);
        x[0] = (uint64_t)(int64_t)rc;
        return READY;
    }
    if (phase == 2) {
        if (fs_queued_op(threads[i].ctx.c.x[8])) return queue_fs_svc(i);
        return user_svc(i, tick);
    }
    struct vm_slot *s=&sched.thread[i];uint64_t *x=threads[i].ctx.c.x,a=x[0],b=x[1];
    switch(x[8]){
        case 0:s->status=i>=TEST_THREADS?(int)(a&255):(int)a;return DONE;
        case 2:x[0]=s->proc+1;break;
        case 3:x[0]=0;break;
        case 4:
            x[0]=(uint64_t)(int64_t)(a>VM_PORTS?-22:vm_send(&sched,i,(unsigned)a,b));
            if(x[0]==(uint64_t)-13)rights_denied++;
            if(i==SENDER&&a==1&&!x[0]&&cpu==fixture_cpu(3)&&sched.thread[RECEIVER].state==WAIT){sent_cross=1;ipi(fixture_mask(2));}
            break;
        case 5:{struct vm_msg m;int rc=b>VM_PORTS?-22:vm_recv(&sched,i,(unsigned)b,&m);
            if(rc==-13)rights_denied++;
            if(!rc){x[0]=0;x[1]=m.from;x[2]=m.value;}
            else if(rc!=-11||!a)x[0]=(uint64_t)(int64_t)rc;
            else if(a>6000)x[0]=(uint64_t)-22;
            else {s->wait_port=(unsigned)b;s->deadline=tick+a;if(i==RECEIVER&&cpu==fixture_cpu(2)){receiver_blocked=1;enqueue(SENDER);}return WAIT;}}break;
        case 6:if(!a||a>6000)x[0]=(uint64_t)-22;else{s->deadline=tick+a;return SLEEP;}break;
        case 7:x[0]=tick;break;
        case 8:x[0]=i+1;break;
        case 10:case 11:case 12:case 13:
            if(s->proc!=SHARED_PROC){x[0]=(uint64_t)-13;break;}
            if(x[8]==10){int rc=vm_mutex_take(&syncobj,i);if(rc==-11){mutex_blocked++;__atomic_fetch_or((uint64_t *)(images[SHARED_PROC]+SHARED_FLAGS),1,__ATOMIC_RELEASE);return MUTEX_WAIT;}
                x[0]=(uint64_t)(int64_t)rc;if(!rc&&i==SHARED_A&&sched.thread[SHARED_B].state==SLEEP)enqueue(SHARED_B);}
            else if(x[8]==11)x[0]=(uint64_t)(int64_t)vm_mutex_unlock(&sched,&syncobj,i);
            else if(x[8]==12){if(vm_sem_take(&syncobj)){sem_blocked++;__atomic_fetch_or((uint64_t *)(images[SHARED_PROC]+SHARED_FLAGS),2,__ATOMIC_RELEASE);return SEM_WAIT;}x[0]=0;}
            else {if(syncobj.sem==UINT32_MAX)x[0]=(uint64_t)-75;else{syncobj.sem++;x[0]=0;}}break;
        case 30:case 31:case 34:x[0]=(uint64_t)create_child(i,x[8]==31?2:1,x[8]==34);break;
        case 32:case 33:{if(!parent_ok(i)){x[0]=(uint64_t)-13;break;}unsigned kind=x[8]==32?1:2;
            int64_t rc=collect_child(i,a,kind);if(rc==-11){life[i].waiting=a;s->wait_port=kind;return JOIN_WAIT;}x[0]=(uint64_t)rc;break;}
        case 35:{int rc=exec_child(i);if(rc)x[0]=(uint64_t)(int64_t)rc;break;}
        default:x[0]=(uint64_t)-38;break;
    }
    return READY;
}
static int finished(void){for(unsigned i=0;i<TEST_THREADS;i++)if(sched.thread[i].state!=DONE&&sched.thread[i].state!=FAULT)return 0;return 1;}
static int fault_ok(unsigned i,uint64_t addr){return sched.thread[i].state==FAULT&&((threads[i].esr>>26)&63)==0x24&&threads[i].far==addr;}
static unsigned report(void){
    unsigned ok=1;
    for(unsigned c=0;c<cpu_count;c++){puts("[SMP] CPU ");dec(c);puts(" timer IRQs=");dec(core_irq[c]);puts(" IPI=");dec(core_ipi[c]);puts("\n");if(!core_irq[c]||!core_ipi[c])ok=0;}
    for(unsigned i=0;i<TEST_THREADS;i++){struct vm_slot *s=&sched.thread[i];puts("[SMP] TID ");dec(i+1);puts(" PID=");dec(s->proc+1);puts(" state=");dec(s->state);puts(" IRQs=");dec(s->irq);puts(" CPUs=");hex(s->mask);puts(" migrations=");dec(s->migrations);puts(" status=");dec((unsigned)s->status);puts("\n");
        if(i<WORKERS&&(s->state!=DONE||s->status||s->irq<QUANTA||*(uint64_t *)(images[i]+0x10000)!=i+1))ok=0;
    }
    puts("[SMP] mask=");hex(sched.cpu_mask);puts(" peak owners=");dec(sched.peak);puts("\n");
    if (sched.cpu_mask != present_cpus || sched.peak != cpu_count) ok=0;
    if (cpu_count > 1 && (!sched.thread[0].migrations || (sched.thread[0].mask & 3) != 3)) ok=0;
    if(!receiver_blocked||!sent_cross||sched.thread[RECEIVER].state!=DONE||sched.thread[RECEIVER].status||sched.thread[SENDER].state!=DONE||sched.thread[SENDER].status){puts("[CHECK] FAIL cross-core IPC\n");ok=0;}
    if(sched.thread[TIMEOUT].state!=DONE||sched.thread[TIMEOUT].status){puts("[CHECK] FAIL receive timeout\n");ok=0;}else puts("[CHECK] PASS receive timeout\n");
    if(!fault_ok(KFAULT,0x40000000)||!fault_ok(GFAULT,0x801fb000)||!fault_ok(XFAULT,NM_BASE))ok=0;
    if (!inherited_boosts || sched.thread[SHARED_A].inherited || sched.thread[SHARED_B].inherited ||
        futex_wakeups != 1 || futex_timeouts != 1 || futex_queue.mask) {
        puts("[MACH] FAIL priority/futex counters: donations=");dec(inherited_boosts);
        puts(" owner boost=");dec(sched.thread[SHARED_A].inherited);
        puts(" wakeups=");dec(futex_wakeups);puts(" timeouts=");dec(futex_timeouts);puts("\n");
        ok=0;
    }
    else puts("[MACH] PASS priority inheritance and private futex wait, wake and timeout\n");
    puts("[MACH] shared counter=");dec((unsigned)*(uint64_t *)(images[SHARED_PROC]+SHARED_DATA));puts(" mutex blocks=");dec(mutex_blocked);puts(" semaphore blocks=");dec(sem_blocked);puts(" rights denied=");dec(rights_denied);puts(" steals=");dec(sched.steals);puts("\n");
    if(*(uint64_t *)(images[SHARED_PROC]+SHARED_DATA)!=2||!mutex_blocked||!sem_blocked||rights_denied!=3||syncobj.owner!=-1||syncobj.sem||sched.proc[SHARED_PROC].threads!=2)ok=0;
    for(unsigned i=SHARED_A;i<=SHARED_B;i++)if(sched.thread[i].state!=DONE||sched.thread[i].status)ok=0;
    for(unsigned c=0;c<VM_CPUS;c++)if(sched.runq[c]||sched.current[c]!=-1)ok=0;
    unsigned vok=1;
    for(unsigned i=VM_A;i<=VM_B;i++)if(sched.thread[i].state!=DONE||sched.thread[i].status)vok=0;
    if(!fault_ok(VM_RO,VP_BASE)||!(threads[VM_RO].esr&(1u<<6))||(threads[VM_RO].esr&63)<12||(threads[VM_RO].esr&63)>15)vok=0;
    if(!fault_ok(VM_UNMAP,VP_BASE)||(threads[VM_UNMAP].esr&63)<4||(threads[VM_UNMAP].esr&63)>7)vok=0;
    if(*(uint64_t *)(images[SHARED_PROC]+SHARED_FLAGS)!=63)vok=0;
    if(demand_faults!=WORKERS*8+5||cow_faults!=2||shared_maps!=1||pool.used||reclaimed!=TEST_PROCS||vm_cpu_mask!=present_cpus)vok=0;
    puts("[VM] sibling remap flags=");dec((unsigned)*(uint64_t *)(images[SHARED_PROC]+SHARED_FLAGS));puts("\n");
    puts("[VM] demand=");dec(demand_faults);puts(" COW=");dec(cow_faults);puts(" shared=");dec(shared_maps);puts(" TLBI=");dec(tlbi_count);puts(" CPU mask=");hex(vm_cpu_mask);puts(" peak pages=");dec(pool.peak);puts(" live pages=");dec(pool.used);puts(" reclaimed tasks=");dec(reclaimed);puts("\n");
    puts(vok?"[VM] PASS mandatory VM checks\n":"[VM] FAIL mandatory VM checks\n");if(!vok)ok=0;
    puts(ok?"[SMP] PASS v0.5 regression checks\n":"[SMP] FAIL v0.5 regression checks\n");return ok;
}
static void start_lifecycle(uint64_t tick){
    phase=1;phase_start=tick;phase_demand=demand_faults;phase_cow=cow_faults;phase_reclaimed=reclaimed;
    for(unsigned k=0;k<PARENTS;k++){
        unsigned i=TEST_THREADS+k,p=TEST_PROCS+k;reset_slot(i,p);
        proc_busy[p]=1;sched.proc[p].threads=1;vm_live[p]=1;
        if(load_image(i,p,0,13,k))fail("parent ELF");sched.thread[i].affinity=fixture_mask(k);enqueue(i);
    }
    puts("[LIFE] four dynamic lifecycle supervisors started\n");ipi(present_cpus);
}
static int life_finished(void){
    for(unsigned i=TEST_THREADS;i<CHILD_FIRST;i++)if(sched.thread[i].state!=DONE&&sched.thread[i].state!=FAULT)return 0;
    return 1;
}
static unsigned life_report(void){
    unsigned ok=1;
    for(unsigned i=TEST_THREADS;i<CHILD_FIRST;i++){struct vm_slot *t=&sched.thread[i];if(t->state!=DONE||t->status)ok=0;puts("[LIFE] parent TID=");dec(i+1);puts(" state=");dec(t->state);puts(" status=");dec((unsigned)t->status);puts("\n");}
    for(unsigned i=CHILD_FIRST;i<VM_THREADS;i++)if(life[i].kind||sched.thread[i].state!=FREE)ok=0;
    for(unsigned p=PROC_FIRST;p<VM_PROCS;p++)if(proc_busy[p]||vm_live[p]||sched.proc[p].threads)ok=0;
    for(unsigned p=TEST_PROCS;p<PROC_FIRST;p++)if(vm_live[p])ok=0;
    for(unsigned c=0;c<VM_CPUS;c++)if(sched.runq[c]||sched.current[c]!=-1)ok=0;
    unsigned n=PARENTS*ROUNDS;
    if(spawned!=n||forked!=n||joined!=n||waited!=2*n||execed!=n||stale_denied!=3*n||reused<3*n-(VM_THREADS-CHILD_FIRST)||pool.used||demand_faults-phase_demand!=n||cow_faults-phase_cow!=n||reclaimed-phase_reclaimed!=2*n+PARENTS||life_cpu_mask!=present_cpus)ok=0;
    puts("[LIFE] spawn=");dec(spawned);puts(" fork=");dec(forked);puts(" exec=");dec(execed);puts(" join=");dec(joined);puts(" wait=");dec(waited);puts(" stale rejected=");dec(stale_denied);puts(" reused=");dec(reused);puts("\n");
    puts("[LIFE] demand=");dec(demand_faults-phase_demand);puts(" COW=");dec(cow_faults-phase_cow);puts(" live pages=");dec(pool.used);puts(" reclaimed=");dec(reclaimed-phase_reclaimed);puts(" CPU mask=");hex(life_cpu_mask);puts("\n");
    puts(ok?"[LIFE] PASS mandatory lifecycle checks\n":"[LIFE] FAIL mandatory lifecycle checks\n");return ok;
}
static void start_userspace(void){
    /* All regression threads have exited, no CPU owns a user context. Keep
     * the scheduler lock held (never memset the lock), reset slot state. */
    phase=2;for(unsigned i=0;i<VM_THREADS;i++){reset_slot(i,0);life_close(&life[i]);}
    for(unsigned p=0;p<VM_PROCS;p++){proc_busy[p]=0;sched.proc[p]=(struct vm_proc){0};if(vm_live[p])fail("live task before init");}
    if(vf_add(&vfs,"/",VF_DIR,0,0)<0||vf_add(&vfs,"/bin",VF_DIR,0,0)<0||vf_add(&vfs,"/sbin",VF_DIR,0,0)<0||vf_add(&vfs,"/etc",VF_DIR,0,0)<0||vf_add(&vfs,"/dev",VF_DIR,0,0)<0||vf_add(&vfs,"/dev/console",VF_CON,0,0)<0||vf_add(&vfs,"/dev/null",VF_NULL,0,0)<0||vf_archive(&vfs,ramfs_start,(size_t)(ramfs_end-ramfs_start)))fail("initramfs format");
    int sr=storage_probe_status;if(!sr){int rr=tx_recover(&txn,&disk);if(rr<0){sr=rr;puts("[JBD2] recovery refused; code=");hex((uint64_t)(int64_t)rr);puts("\n");}else{if(rr){puts("[JBD2] recovery complete; committed=");dec(rr==2);puts("\n");}sr=storage_mount(&disk,&vfs);}}
    if(sr){puts("[STORAGE] EXT4 not mounted; code=");hex((uint64_t)(int64_t)sr);puts("\n");}
    else{puts("[STORAGE] VirtIO Block online; sectors=");dec((unsigned)disk.cache.dev.sectors);puts("\n[EXT4] mounted /disk read-only; block size=");dec(disk.fs.bs);puts("\n");int pr=persist_enable(&persistent,&disk,&vfs);if(!pr){puts("[PERSIST] fixed-file writes enabled; flush negotiated\n");int tr=tx_enable(&txn,&disk,&persistent);if(!tr)puts("[JBD2] metadata operations enabled; audited allocation\n");else {puts("[JBD2] create disabled; code=");hex((uint64_t)(int64_t)tr);puts("\n");}}else{puts("[PERSIST] read-only; code=");hex((uint64_t)(int64_t)pr);puts("\n");}}
    int idx=vf_lookup(&vfs,"/sbin/init");if(idx<0)fail("missing init");
    proc_busy[0]=1;sched.proc[0].threads=1;vm_live[0]=1;invalidate_asid(0);if(file_elf(0,0,&vfs.node[idx]))fail("init ELF");if(launch_request(0,0,"/sbin/init"))fail("init argv");launch_stack(0);proc_caps[0]=VM_CAP_ALL;stdio_open(0);enqueue(0);puts("[VFS] InitRAMFS mounted read-only; starting PID 1\n");ipi(present_cpus);
}
static void dispatch(unsigned cpu){
    int first=1;
    for(;;){
        if(__atomic_load_n(&stop,__ATOMIC_ACQUIRE))park();
        if(cpu==0&&__atomic_load_n(&vio_online,__ATOMIC_ACQUIRE))vio_notify();
        vm_lock(&sched);uint64_t tick=ticks();if(cpu==0&&phase==2){vnet_poll(&netdev,&network);display_poll();}wake(tick);
        if(cpu==0&&!phase&&(finished()||tick>2000)){
            if(!finished())fail("regression deadline");regression_ok=report();if(!regression_ok)fail("regression");start_lifecycle(tick);
        }
        if(cpu==0&&phase==1&&(life_finished()||tick-phase_start>2000)){
            if(!life_finished())fail("lifecycle deadline");unsigned ok=life_report();if(!ok||!regression_ok)fail("lifecycle");puts("[SMP] PASS all mandatory checks\n");start_userspace();
        }
        if(cpu==0&&phase==2)fs_worker();
        if(cpu==0&&phase==2&&(sched.thread[0].state==DONE||sched.thread[0].state==FAULT)
           && !shutdown_waiters()){
            if(sched.thread[0].state!=DONE||sched.thread[0].status)fail("init exit");if(persist_sync(&persistent,&disk))fail("persistent flush at shutdown");
            if (disk.mounted) {
                if (!fs_completed || !fs_wait_sleeps || !fs_wait_irqs ||
                    fs_waiters.count || fs_pending_close) fail("filesystem worker regression");
                puts("[BIO] PASS deferred filesystem calls=");dec(fs_completed);
                puts(" IRQ wakeups=");dec(fs_wait_irqs);
                puts(" WFI waits=");dec(fs_wait_sleeps);
                puts(" concurrent timer preemptions=");dec(fs_concurrent_ticks);puts("\n");
            }
            for(unsigned j=0;j<SV_PIPES;j++)if(services.pipes[j].readers||services.pipes[j].writers)fail("pipe leak");for(unsigned j=0;j<SV_PTYS;j++)if(services.ptys[j].refs[0]||services.ptys[j].refs[1])fail("pty leak");for(unsigned j=0;j<SV_PORTS;j++)if(services.names.ports[j].owner)fail("port leak");puts("[SERVICES] PASS resource cleanup\n[USER] PASS clean shutdown\n");
            for(unsigned j=0;j<VN_SOCKETS;j++)if(network.sockets[j].owner)fail("network handle leak");if(display_owner)fail("display owner leak");
            if (pool.used) fail("frame leak at shutdown");
            if (adopted_tasks) {
                if (reaped_orphans < adopted_tasks) fail("orphan leak");
                puts("[MACH] PASS orphan adoption and reaping; adopted=");
                dec(adopted_tasks);puts("\n");
            }
            if (block_service && vk_release(block_service)) fail("block reference release");
            vk_shutdown(&board.registry);
            __atomic_store_n(&stop,1,__ATOMIC_RELEASE);vm_unlock(&sched);shutdown();
        }
        int i=vm_claim(&sched,cpu);
        if(first){
            if(i!=(int)cpu){vm_unlock(&sched);fail("first dispatch affinity");}
            /* Test fixture: all four initial tasks are claimed before any ERET. */
            unsigned mask=__atomic_load_n(&boot_claimed,__ATOMIC_RELAXED)|(1u<<cpu);
            if(mask==present_cpus)for(unsigned j=cpu_count;j<TEST_THREADS;j++)if(j!=SENDER&&j!=SHARED_B)enqueue(j);
            __atomic_store_n(&boot_claimed,mask,__ATOMIC_RELEASE);
        }
        if (i >= 0 && sched.thread[i].cancelled) {
            sched.thread[i].status = 128 + (int)sched.thread[i].cancelled;
            if (vm_release(&sched, cpu, (unsigned)i, DONE)) fail("cancel ready owner");
            finish_task((unsigned)i);
            wake(ticks());
            vm_unlock(&sched);
            continue;
        }
        if(i>=0&&(unsigned)i>=TEST_THREADS)life_cpu_mask|=1u<<cpu;
        uint64_t idle = phase == 2 && i < 0 ? idle_interval() : 0;
        vm_unlock(&sched);
        if(first){
            while(__atomic_load_n(&boot_claimed,__ATOMIC_ACQUIRE)!=present_cpus)asm volatile("yield");
            first=0;
#ifdef VM_BIO_TEST
            if (cpu == 0) bio_test_timeout();
#endif
        }
        if(i<0){
            if (idle) sleep_until_irq(idle);
            else asm volatile("yield"); /* preserve early SMP test interleaving */
            continue;
        }
        switch_root(proc_root(sched.thread[i].proc));timer_on();int event=native_enter(&threads[i].ctx);
        uint64_t esr,far;asm volatile("mrs %0,esr_el1; mrs %1,far_el1":"=r"(esr),"=r"(far));
        int irq=-1;if(event==2)irq=irq_ack();timer_off();switch_root(pa(kernel_root));
        vm_lock(&sched);struct vm_slot *s=&sched.thread[i];enum vm_state state=READY;
        if (s->cancelled) {
            s->status = 128 + (int)s->cancelled;
            state = DONE;
        } else if(event==2&&irq==30){
            core_irq[cpu]++;s->irq++;
            if (__atomic_load_n(&fs_worker_waiting, __ATOMIC_ACQUIRE)) fs_concurrent_ticks++;
            /* Deterministic migration test: one quantum on CPU0, next on CPU1. */
            if(!phase&&s->irq==1&&(unsigned)i<cpu_count)s->affinity=i==0?fixture_mask(1):present_cpus;
            if(!phase&&i==0&&s->irq==2)s->affinity=present_cpus;
            if(!phase&&(unsigned)i<WORKERS&&s->irq>=QUANTA)*(volatile uint64_t *)(images[i]+0x10008)=1;
        }else if(event==2&&(irq==1||irq>=1020||(vio_online&&irq==(int)vio_irq_id()))){if(irq==1)core_ipi[cpu]++;}
        else if(event==1&&((esr>>26)&63)==0x15&&(esr&0xffff)==0)state=svc((unsigned)i,cpu,ticks());
        else if(event==1&&resolve_fault(s->proc,far,esr,cpu))state=READY;
        else{threads[i].esr=esr;threads[i].far=far;state=FAULT;}
        if((state==DONE||state==FAULT)&&syncobj.owner==i)vm_mutex_unlock(&sched,&syncobj,(unsigned)i);
        if(vm_release(&sched,cpu,(unsigned)i,state)){vm_unlock(&sched);fail("ownership invariant");}
        if (state == DONE || state == FAULT) finish_task((unsigned)i);
        wake(ticks());vm_unlock(&sched);
    }
}
void secondary_main(unsigned cpu){mmu_on();gic_cpu();__atomic_fetch_or(&online,1u<<cpu,__ATOMIC_ACQ_REL);while(!__atomic_load_n(&started,__ATOMIC_ACQUIRE))asm volatile("yield");bio_smp_test(cpu);dispatch(cpu);}
void primary_main(unsigned cpu, uintptr_t dtb){
    (void)cpu;REG(UART+0x30)=0;REG(UART+0x24)=13;REG(UART+0x28)=1;REG(UART+0x2c)=0x60;REG(UART+0x30)=0x301;puts("[SMP] VibeMach Native " VM_VERSION " asynchronous block transport\n");
    asm volatile("mrs %0,cntfrq_el0":"=r"(frequency));if(frequency<100)fail("timer frequency");quantum=frequency/100;
    /* With stage-1 translation disabled, EL1 data accesses can have Device
     * attributes. An unaligned store emitted by the compiler during vm_init
     * then raises an alignment abort. Only construct aligned descriptors
     * before enabling Normal RAM mappings; initialize scheduler afterwards. */
    tables();mmu_on();puts("[SMP] MMU on\n");
    vm_init(&sched);puts("[SMP] scheduler initialized\n");
    gic_dist();gic_cpu();puts("[SMP] GIC ready\n");
    platform_init(dtb);
#ifdef VM_BIO_TEST
    bio_test_check_disk();
#endif
    for(unsigned i=0;i<TEST_THREADS;i++){
        unsigned mode=i<WORKERS?0:i==RECEIVER?1:i==SENDER?2:i==KFAULT?3:i==GFAULT?4:i==XFAULT?5:i==TIMEOUT?6:i==SHARED_A?7:i==SHARED_B?8:i==VM_A?9:i==VM_B?10:i==VM_RO?11:12;
        unsigned peer=i==RECEIVER?SENDER+1:i==SENDER?RECEIVER+1:0;
        if(load(i,mode,peer))fail("ELF load");
    }
    asm volatile("dsb ish; ic iallu; dsb ish; isb":::"memory");
    seed_pair(0,0,0);seed_pair(1,1,0x1234);
    puts("[SMP] ELF tasks loaded\n");
    /* QEMU exposes dense CPU affinity IDs and returns INVALID_PARAMS for
     * an affinity that does not exist on a smaller virtual machine. */
    __atomic_store_n(&online,1,__ATOMIC_RELEASE);
    cpu_count = 1;
    for (unsigned c = 1; c < VM_CPUS; c++) {
        long rc = psci(0xc4000003, c, pa(secondary_entry), c);
        if (rc == -2) break;
        if (rc) {
            puts("[SMP] CPU_ON rc=");hex((uint64_t)rc);puts("\n");
            fail("PSCI CPU_ON");
        }
        cpu_count++;
    }
    present_cpus = (1u << cpu_count) - 1;
    sched.present = present_cpus;
    for (unsigned i=0;i<cpu_count;i++){sched.thread[i].affinity=1u<<i;enqueue(i);}
    sched.proc[RECEIVER].rights[0]=VM_RECV;sched.proc[SENDER].rights[0]=VM_SEND;sched.proc[TIMEOUT].rights[1]=VM_RECV;
    sched.thread[SHARED_A].affinity=fixture_mask(0);sched.thread[SHARED_B].affinity=fixture_mask(1);
    sched.thread[SHARED_A].priority=1;sched.thread[SHARED_B].priority=3;
    sched.thread[RECEIVER].affinity=fixture_mask(2);sched.thread[SENDER].affinity=fixture_mask(3);
    sched.thread[VM_A].affinity=fixture_mask(2);sched.thread[VM_B].affinity=fixture_mask(3);
    sched.thread[VM_RO].affinity=fixture_mask(0);sched.thread[VM_UNMAP].affinity=fixture_mask(1);
    for(unsigned i=cpu_count;i<TEST_THREADS;i++){sched.thread[i].state=SLEEP;sched.thread[i].deadline=UINT64_MAX;}
    uint64_t start=now();while(__atomic_load_n(&online,__ATOMIC_ACQUIRE)!=present_cpus){
        if(now()-start>frequency*3)fail("secondary timeout");
        asm volatile("yield");
    }
    puts("[SMP] online mask=");hex(present_cpus);puts("\n");
    epoch=now();__atomic_store_n(&started,1,__ATOMIC_RELEASE);
    bio_smp_test(0);vio_wait_result=fs_block_wait;ipi(present_cpus);dispatch(0);

}
