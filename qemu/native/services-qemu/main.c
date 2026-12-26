/* Shared ARM64 scheduler, VM, IPC, VFS and userspace. */
#include <stdint.h>
#include <stddef.h>
#include "sched.h"
#include "vm_pages.h"
#include "lifecycle.h"
#include "vfs.h"
#include "services.h"
#include "storage.h"
#include "abi/audio_calls.h"
#include "virtio-rng.h"
#include "net.h"
#include "gpu-wire.h"
#include "input.h"
#ifndef VM_TARGET_PI
#include "vibebios/io.h"
#endif
#ifndef VM_TARGET_PI
#include "vibebios/drivers.h"
#endif
#include "launch.h"
#include "qemu-platform.h"
#ifdef VM_TARGET_PI
#include "pi-platform.h"
#include "vibebios/pi-drivers.h"
#include "pi-partition.h"
#include "pi-net.h"
#include "fat32-read.h"
#include "vm-pi-driver.h"
#include "vibe/libc.h"
#endif
#include "vm_clock.h"
#include "zone.h"
#include "futex.h"
#include "futex-key.h"
#include "file-map.h"
#include "mutex_sched.h"
#include "abi/futex_calls.h"
#include "abi/thread_calls.h"
#include "abi/port_calls.h"
#include "abi/task_control.h"
#include "range-write.h"
#include "native_elf.h"
#include "posix-fd.h"
#include "spawn-plan.h"
#define ALIGNED __attribute__((aligned(4096)))
#define UXN (1ULL<<54)
#define PXN (1ULL<<53)
#define USER (1ULL<<6)
#define RO (1ULL<<7)
#define NG (1ULL<<11)
#include "vibebios/abi.h"
#ifdef VM_TARGET_PI
extern const struct vb_ops bios;
#else
#include "vibebios/platform.h"
static unsigned rtc_ready;
#endif

#define TEST_THREADS 20u
#define TEST_PROCS 19u
#define PARENTS 4u
#define CHILD_FIRST (TEST_THREADS+PARENTS)
#define PROC_FIRST (TEST_PROCS+PARENTS)
#define FIXTURE_CHILD_END (CHILD_FIRST+8u)
#define PROCESS_CHILD_END (CHILD_FIRST+VM_PROCS-PROC_FIRST)
_Static_assert(PROCESS_CHILD_END<=VM_THREADS,"process slot range");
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
static unsigned futex_pins[VM_THREADS];
static unsigned inherited_boosts, futex_wakeups, futex_timeouts;
static _Atomic unsigned core_ipi[VM_CPUS]; static unsigned mutex_blocked,sem_blocked,rights_denied;
static uint64_t roots[VM_PROCS][512] ALIGNED, user_l2[VM_PROCS][512] ALIGNED, user_l3[VM_PROCS][512] ALIGNED;
/* NM_EXT_BASE..USER_VA_END: extended executable, stack and heap windows.
 * Tables are reserved, but image and heap physical pages are allocated from PMM. */
#define EXT_L2_FIRST ((NM_EXT_BASE-NM_BASE)/0x200000ULL)
_Static_assert(NM_EXT_BASE>=NM_STACK_TOP && NM_EXT_BASE%0x200000ULL==0,"extended image alignment");
#define USER_VA_END (VM_ANON_EXT_BASE+(uint64_t)VM_ANON_EXT_PAGES*VM_ANON_PAGE_BYTES)
#define EXT_L2_COUNT ((USER_VA_END-NM_EXT_BASE)/0x200000ULL)
_Static_assert(EXT_L2_COUNT+EXT_L2_FIRST<=512,"user L2 bounds");
_Static_assert(NM_EXT_BASE+NM_EXT_IMAGE<=NM_EXT_STACK_TOP-NM_EXT_STACK_PAGES*NM_PG,"image/stack overlap");
static uint64_t extended_l3[VM_PROCS][EXT_L2_COUNT][512] ALIGNED;
#if VM_GC_PAGES
_Static_assert(VM_GC_BASE%(1ULL<<30)==0 && VM_GC_PAGES%512==0, "GC table alignment");
_Static_assert(VM_GC_PAGES<=512*512 && VM_GC_BASE>>30<512, "GC table bounds");
static uint64_t gc_l2[VM_PROCS][512] ALIGNED;
static uint64_t gc_l3[VM_PROCS][VM_GC_PAGES/512][512] ALIGNED;
#endif
static uint32_t extended_frames[VM_PROCS][NM_EXT_PAGES];
static uint8_t extended_stack[VM_THREADS][NM_EXT_STACK_PAGES*NM_PG] ALIGNED;
static unsigned extended_task[VM_PROCS];
static uint64_t kernel_root[512] ALIGNED;
#ifdef VM_TARGET_PI
static uint64_t pi_ram_root[512] ALIGNED;
#endif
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
static uint32_t posix_tid[VM_THREADS];
static uint64_t clear_tid[VM_THREADS];
static unsigned group_exiting[VM_PROCS],group_signal[VM_PROCS],group_status[VM_PROCS];
static unsigned proc_leader(unsigned p){
    if(!p)return 0;
    for(unsigned j=CHILD_FIRST;j<VM_THREADS;j++)if(life[j].kind==1&&sched.thread[j].proc==p)return j;
    return VM_THREADS;
}
static unsigned thread_tid(unsigned i){return posix_tid[i]?posix_tid[i]:sched.thread[i].proc+1;}
static int is_posix_worker(unsigned i){return i>0&&(i<CHILD_FIRST||i>=PROCESS_CHILD_END)&&life[i].kind==2;}

static unsigned proc_busy[VM_PROCS], stack_no[VM_THREADS];
static struct vf_fs vfs;
static struct storage disk;
#ifdef VM_TARGET_PI
static struct fat32_volume boot_volume;
static int pi_wifi_requested, pi_wifi_busy, pi_audio_requested, pi_v3d_requested;
static uint64_t pi_hw_after;
static int pi_first_frame, pi_console_usable;
static struct pi_slice pi_data;
static uint64_t pi_wall_anchor;
#ifndef VM_PI_EPOCH
#define VM_PI_EPOCH 0
#endif
static uint64_t pi_wall_seed=VM_PI_EPOCH;
#endif
static struct persist persistent={.node=-1};
static struct transaction txn;
static unsigned char md_io[MD_LIMIT] ALIGNED;
static unsigned char disk_io[4096] ALIGNED, disk_elf[NM_EXT_FILE_MAX] ALIGNED;
static uint8_t elf_plan_scratch[NM_EXT_PAGES];
static struct vf_table fds[VM_PROCS];
static struct pf_state posix_fds;
static char cwd[VM_PROCS][VF_PATH];
static unsigned proc_caps[VM_PROCS];
static unsigned proc_umask[VM_PROCS];
/* Serialized by the filesystem worker, retained across its disk waits. */
static struct vm_launch_data launch_data;
static struct vm_spawn_plan spawn_plan;
static struct vm_spawn_fds spawn_request;
static struct sv_state services;
_Static_assert(SV_TASKS == VM_PROCS, "port space task count");
static unsigned phase, regression_ok, spawned, forked, joined, waited, execed, stale_denied, reused, life_cpu_mask;
static unsigned phase_demand,phase_cow,phase_reclaimed;
static uint64_t phase_start;
#ifndef VM_TARGET_PI
static uint64_t life_last_tick;
static unsigned life_progress,life_rescues;
/* Count completed operations, never polling, timer or dispatch events. */
static int life_timeout(uint64_t tick){
    unsigned progress=spawned+forked+joined+waited+execed+stale_denied;
    if(progress!=life_progress){
        life_progress=progress;
        life_last_tick=tick;
    }
    return tick-life_last_tick>2000 || tick-phase_start>12000;
}
#endif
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
static struct vm_board board;
static struct vk_dma_pool dma_pool;
static unsigned char dma_pages[VK_DMA_MAX_PAGES * VK_DMA_PAGE_SIZE] ALIGNED;
static struct vrng entropy;
#ifndef VM_TARGET_PI
static void net_receive(const uint8_t *,unsigned);
#endif
static struct vn_net network;
#ifdef VM_TARGET_PI
static struct pi_net_queue pi_net_tx;
static uint64_t pi_dhcp_retry;
#endif


static unsigned desktop_auto;
#ifdef VM_TARGET_PI
static uint32_t framebuffer[VB_PI_DISPLAY_MAX_WIDTH * VB_PI_DISPLAY_MAX_HEIGHT] ALIGNED;
enum pi_flip_state { PI_FLIP_IDLE, PI_FLIP_QUEUED, PI_FLIP_COMPLETE };
static enum pi_flip_state pi_flip;
static int pi_flip_result;
#else
static uint32_t framebuffer[VG_WIDTH*VG_HEIGHT] ALIGNED;
#endif
static unsigned display_owner; /* process slot + 1 */
static unsigned clipboard_length;
static uint8_t clipboard[VM_CLIPBOARD_MAX];
#ifdef VM_TARGET_PI
/* Called with scheduler lock held, as with the former in-core console. */
int vb_pi_console_input_enabled(void){return !display_owner;}
static void input_clear(void){vb_pi_input.clear();}
static int input_get(struct vm_input_event *e){return vb_pi_input.get(e);}
#else
static void input_clear(void){vb_input.clear();}
static int input_get(struct vm_input_event *e){return vb_input.get(e);}
#endif
extern unsigned char __bss_end[];
static struct vk_device *block_service;
#ifndef VM_TARGET_PI
static unsigned bio_ready, bio_drained, bio_finished;
static unsigned bio_callback_mask;
#endif
static struct vm_waitq fs_waiters;
static uint64_t fs_pending_close;
static unsigned fs_active, fs_completed;
#ifndef VM_TARGET_PI
static unsigned fs_wait_irqs, fs_wait_sleeps;
#endif
static unsigned fs_worker_waiting, fs_concurrent_ticks, adopted_tasks, reaped_orphans;
#ifdef VM_IO_CANCEL_TEST
static int cancel_test_thread = -1;
static int fs_current_thread = -1;
#endif
extern const unsigned char worker_start[],worker_end[],ramfs_start[],ramfs_end[];
extern void secondary_entry(void);
extern int native_enter(struct context *);
#ifndef VM_TARGET_PI
typedef uint64_t ram_word __attribute__((may_alias));
void *memset(void *dst,int v,size_t n){
    unsigned char *p=dst;unsigned char byte=(unsigned char)v;
    while(n&&((uintptr_t)p&7)){*p++=byte;--n;}
    uint64_t word=UINT64_C(0x0101010101010101)*byte;
    while(n>=32){ram_word *w=(ram_word*)p;w[0]=word;w[1]=word;w[2]=word;w[3]=word;p+=32;n-=32;}
    while(n>=8){*(ram_word*)p=word;p+=8;n-=8;}
    while(n--)*p++=byte;
    return dst;
}
void *memcpy(void *dst,const void *src,size_t n){
    unsigned char *p=dst;const unsigned char *q=src;
    if(!(((uintptr_t)p^(uintptr_t)q)&7)){
        while(n&&((uintptr_t)p&7)){*p++=*q++;--n;}
        while(n>=32){ram_word *w=(ram_word*)p;const ram_word *r=(const ram_word*)q;
            w[0]=r[0];w[1]=r[1];w[2]=r[2];w[3]=r[3];p+=32;q+=32;n-=32;}
        while(n>=8){*(ram_word*)p=*(const ram_word*)q;p+=8;q+=8;n-=8;}
    }else if(!(((uintptr_t)p|(uintptr_t)q)&3)){
        while(n>=4){*(vg_word*)p=*(const vg_word*)q;p+=4;q+=4;n-=4;}
    }
    while(n--)*p++=*q++;
    return dst;
}
#endif
static void putc(char c){bios.console_write(c);}
static void puts(const char *s){while(*s){if(*s=='\n')putc('\r');putc(*s++);}}
static int console_input_ready(void){return bios.console_ready();}
static int console_input_byte(void){return bios.console_read();}

#ifdef VM_TARGET_PI
int vibe_errno;
int vm_pi_vlog(const char *format, va_list args) {
    char text[256];
    int result = vibe_vsnprintf(text, sizeof(text), format, args);
    if (result >= 0) puts(text);
    return result;
}

int vm_pi_log(const char *format, ...) {
    va_list args;
    va_start(args, format);
    int result = vm_pi_vlog(format, args);
    va_end(args);
    return result;
}
#endif
static void hex(uint64_t n){puts("0x");for(int i=60;i>=0;i-=4)putc("0123456789abcdef"[(n>>i)&15]);}
static void dec(unsigned n){char b[12];unsigned i=0;do{b[i++]=(char)('0'+n%10);n/=10;}while(n);while(i)putc(b[--i]);}
static uint64_t pa(const void *p){return (uintptr_t)p;}
static uint64_t now(void){return bios.counter();}
static uint64_t ticks(void){return (now()-epoch)/quantum;}
#ifdef VM_TARGET_PI
static uint64_t pi_wall_seconds(void){return pi_wall_seed+(now()-pi_wall_anchor)/frequency;}
/* Only the CPU0 filesystem worker (or startup under the scheduler lock)
 * may access the data slice. Release the scheduler during polling PIO. */
static int pi_data_io(void *context,uint64_t lba,unsigned char *out,const unsigned char *in){
    uint64_t physical; if(pi_slice_lba(context,lba,&physical))return -22;
    __atomic_store_n(&fs_worker_waiting,1,__ATOMIC_RELEASE);
    vm_unlock(&sched);
    int rc=in?vb_pi_storage.write(0,physical,in):vb_pi_storage.read(0,physical,out);
    vm_lock(&sched);
    __atomic_store_n(&fs_worker_waiting,0,__ATOMIC_RELEASE);
    return rc;
}
static int pi_data_read(void *context,uint64_t lba,unsigned char *out){return pi_data_io(context,lba,out,0);}
static int pi_data_write(void *context,uint64_t lba,const unsigned char *in){return pi_data_io(context,lba,0,in);}
static int pi_data_flush(void *context){
    (void)context;vm_unlock(&sched);int rc=vb_pi_storage.flush(0);vm_lock(&sched);return rc;
}
#endif
static void park(void){for(;;)asm volatile("wfe":::"memory");}
static void shutdown(void) {
#ifndef VM_TARGET_PI
    bios.power(0);
#endif
    park();
}
void fatal_exception(uint64_t esr,uint64_t far,uint64_t pc){
#ifdef VM_TARGET_PI
    uint64_t control;asm volatile("mrs %0,sctlr_el1":"=r"(control));
    if(!(control&1u)){
        puts("[PI] EARLY EXCEPTION ESR=");hex(esr);puts(" FAR=");hex(far);puts(" PC=");hex(pc);puts("\n");
        park();
    }
#endif
    if(!__atomic_exchange_n(&failed,1,__ATOMIC_ACQ_REL)){puts("[SMP] FAIL kernel exception ESR=");hex(esr);puts(" FAR=");hex(far);puts(" PC=");hex(pc);puts("\n");}
    __atomic_store_n(&stop,1,__ATOMIC_RELEASE);shutdown();
}
static void fail(const char *s){puts("[SMP] FAIL ");puts(s);puts("\n");__atomic_store_n(&stop,1,__ATOMIC_RELEASE);shutdown();}
static void switch_root(uint64_t root){
#ifdef VM_TARGET_PI
    asm volatile("dsb ishst; msr ttbr0_el1,%0; isb; tlbi vmalle1; dsb ish; isb"::"r"(root):"memory");
#else
    /* ASID 0 is kernel; unique nonzero ASIDs label non-global user pages.
       Mapping changes and ASID reuse still invalidate on all CPUs. */
    asm volatile("dsb ishst; msr ttbr0_el1,%0; isb"::"r"(root):"memory");
#endif
}
static void mmu_on(void){
    uint64_t tcr=25ULL|(1ULL<<8)|(1ULL<<10)|(3ULL<<12)|(25ULL<<16)|(1ULL<<23)|(1ULL<<24)|(1ULL<<26)|(3ULL<<28)|(2ULL<<30)|(2ULL<<32);
    uint64_t mair=0xff00,sctlr;
    asm volatile("dsb sy; msr mair_el1,%0; msr tcr_el1,%1; msr ttbr0_el1,%2; isb; tlbi vmalle1; dsb sy; ic iallu; dsb sy; isb"::"r"(mair),"r"(tcr),"r"(pa(kernel_root)):"memory");
    asm volatile("mrs %0,sctlr_el1":"=r"(sctlr));sctlr|=0x100d;
    asm volatile("msr sctlr_el1,%0; isb"::"r"(sctlr):"memory");
}
static void tables(void){
#ifdef VM_TARGET_PI
    const uint64_t block_size = UINT64_C(0x200000);
    for (unsigned i = 0; i < 512; i++) {
        uint64_t address = i * block_size;
        pi_ram_root[i] = address | (address < PI_RAM_LIMIT ? 0x705 | UXN : 0x401 | UXN | PXN);
    }
    kernel_root[0] = pa(pi_ram_root) | 3;
    kernel_root[1] = PI_LOCAL_BASE | 0x401 | UXN | PXN;
#else
    kernel_root[0]=0x401|UXN|PXN; /* 0..1GiB, device, privileged only */
    kernel_root[1]=0x40000000ULL|0x705|UXN; /* RAM identity, privileged only */
#endif
}
static uint64_t user_page(const void *p,unsigned perm){uint64_t d=pa(p)|0x707|NG|USER|PXN;if(!(perm&NM_W))d|=RO;if(!(perm&NM_X))d|=UXN;return d;}
/* Non-global user translations, fixed unique 8-bit ASIDs; kernel mappings global.
 * Live updates use broadcast VAAE1IS (all ASIDs, inner shareable),
 * with break-before-make; recycled ASIDs are invalidated separately. */
static uint64_t proc_root(unsigned p){return pa(roots[p])|((uint64_t)(p+1)<<48);}
static void invalidate_va(uint64_t va){uint64_t operand=va>>12;asm volatile("dsb ishst; tlbi vaae1is,%0; dsb ish; isb"::"r"(operand):"memory");tlbi_count++;}
static void init_gc_window(unsigned p){
#if VM_GC_PAGES
    memset(gc_l2[p],0,sizeof(gc_l2[p]));
    memset(gc_l3[p],0,sizeof(gc_l3[p]));
    roots[p][VM_GC_BASE>>30]=pa(gc_l2[p])|3;
    for(unsigned j=0;j<VM_GC_PAGES/512;j++)gc_l2[p][j]=pa(gc_l3[p][j])|3;
#else
    (void)p;
#endif
}
static int user_span(uint64_t a,uint64_t n){
#if VM_GC_PAGES
    if(a>=VM_GC_BASE&&a<VM_GC_END)return n<=VM_GC_END-a;
#endif
    return a>=NM_BASE&&a<USER_VA_END&&n<=USER_VA_END-a;
}
static uint64_t *pte_at(unsigned p,uint64_t va){
#if VM_GC_PAGES
    if(va>=VM_GC_BASE&&va<VM_GC_END)
        return &gc_l3[p][(va-VM_GC_BASE)>>21][(va>>12)&511u];
#endif
    if(va<NM_BASE||va>=USER_VA_END)return 0;
    unsigned l2=(unsigned)((va-NM_BASE)>>21),l3=(unsigned)((va>>12)&511u);
    if(!l2)return &user_l3[p][l3];
    if(l2<EXT_L2_FIRST||l2>=EXT_L2_FIRST+EXT_L2_COUNT)return 0;
    return &extended_l3[p][l2-EXT_L2_FIRST][l3];
}
static uint64_t page_desc(unsigned p,uint64_t va){uint64_t *d=pte_at(p,va);return d?*d:0;}
static void replace_page(unsigned p,unsigned j,uint64_t d){
    uint64_t va=vp_va(j);uint64_t *pte=pte_at(p,va);if(!pte)fail("anonymous PTE");
    if(*pte){*pte=0;invalidate_va(va);}
    if(d){*pte=d;invalidate_va(va);}
}
static uint64_t slot_desc(const struct vp_slot *v){return v->frame&&(v->perm&VP_R)?user_page(vp_address(&pool,v->frame),v->cow?(v->perm&~VP_W):v->perm):0;}
static unsigned frame_new(void){unsigned f=vp_alloc(&pool);if(f)memset(vp_address(&pool,f),0,VP_SIZE);return f;}
static void frame_drop(unsigned f){if(f&&vp_put(&pool,f))fail("page refcount");}
/* Cache only facts that remain true until unmap_slot clears a page. */
#define VM_SCAN_BLOCK 64u
struct vm_scan_cache {
    unsigned prefix[2];
    unsigned char full[(VP_NORMAL_SLOTS+VM_SCAN_BLOCK-1)/VM_SCAN_BLOCK];
    uint64_t calls, checked, skipped, cycles;
};
static struct vm_scan_cache vm_scan[VM_PROCS];
static void vm_scan_unmap(unsigned p,unsigned j){
    if(j>=VP_NORMAL_SLOTS)return;
    struct vm_scan_cache *c=&vm_scan[p];
    unsigned ext=j>=VP_LEGACY_SLOTS,begin=ext?VP_LEGACY_SLOTS:0;
    if(j-begin<c->prefix[ext])c->prefix[ext]=j-begin;
    c->full[j/VM_SCAN_BLOCK]=0;
}
static int vm_find_run(unsigned p,unsigned need,unsigned extended_first,unsigned *first){
    if(!need||need>VM_ANON_EXT_PAGES)return -22;
    struct vm_scan_cache *c=&vm_scan[p];
    const struct vp_slot *slots=arena[p];
    uint64_t start=now(),checked=0,skipped=0;
    int rc=-12;
    for(unsigned pass=0;pass<2;pass++){
        unsigned ext=!!extended_first ^ pass;
        unsigned begin=ext?VP_LEGACY_SLOTS:0,end=ext?VP_NORMAL_SLOTS:VP_LEGACY_SLOTS;
        if(need>end-begin)continue;
        unsigned j=begin+c->prefix[ext],run=0;
        skipped+=c->prefix[ext];
        while(j<end){
            unsigned block=j/VM_SCAN_BLOCK;
            unsigned stop=(block+1)*VM_SCAN_BLOCK;
            if(stop>end)stop=end;
            unsigned complete=(j%VM_SCAN_BLOCK==0 && stop-j==VM_SCAN_BLOCK);
            if(complete && c->full[block]){
                if(j==begin+c->prefix[ext])c->prefix[ext]+=stop-j;
                skipped+=stop-j;j=stop;run=0;continue;
            }
            unsigned all_used=complete;
            for(;j<stop;j++){
                checked++;
                if(slots[j].perm){
                    run=0;
                    if(j==begin+c->prefix[ext])c->prefix[ext]++;
                }else{
                    all_used=0;
                    if(++run==need){*first=j+1-need;rc=0;goto done;}
                }
            }
            if(all_used)c->full[block]=1;
        }
    }
done:
    c->calls++;c->checked+=checked;c->skipped+=skipped;c->cycles+=now()-start;
    if((c->calls&255u)==0||rc){
        puts("[VM-PERF] proc=");dec(p);puts(" calls=");hex(c->calls);
        puts(" checked=");hex(c->checked);puts(" skipped=");hex(c->skipped);
        puts(" search_ms=");dec((unsigned)(frequency?(c->cycles/frequency)*1000u+((c->cycles%frequency)*1000u)/frequency:0));
        puts("\n");
    }
    return rc;
}
static void unmap_slot(unsigned p,unsigned j){vm_scan_unmap(p,j);struct vp_slot *v=&arena[p][j];replace_page(p,j,0);frame_drop(v->frame);*v=(struct vp_slot){0};}
static int map_anon(unsigned p,uint64_t a,uint64_t len,uint64_t prot){
    unsigned j,n;if(vp_range(a,len,&j,&n)||!vp_map_perm(prot))return -22;
    for(unsigned k=j;k<j+n;k++)if(arena[p][k].perm)return -17;
    for(unsigned k=j;k<j+n;k++)arena[p][k].perm=(unsigned char)prot;
    return 0;
}
static int map_change(unsigned p,uint64_t a,uint64_t len,uint64_t prot,int remove){
    unsigned j,n;if(vp_range(a,len,&j,&n)||(!remove&&!vp_map_perm(prot)))return -22;
    for(unsigned k=j;k<j+n;k++){if(!arena[p][k].perm)return -2;if(!remove&&prot!=VM_PROT_NONE&&arena[p][k].max_perm&&(prot&~arena[p][k].max_perm))return -13;}
    for(unsigned k=j;k<j+n;k++){struct vp_slot *v=&arena[p][k];if(remove)unmap_slot(p,k);else{v->perm=(unsigned char)prot;replace_page(p,k,slot_desc(v));}}
    return 0;
}
/* Only expected lower-EL data aborts; never turn a guard or kernel fault into a mapping. */
static int resolve_fault(unsigned p,uint64_t va,uint64_t esr,unsigned cpu){
    unsigned j,count;
    if((esr>>26)!=0x24||(esr&(1u<<10))||vp_range(va&~(uint64_t)(VP_SIZE-1),VP_SIZE,&j,&count))return 0;
    unsigned fsc=esr&63u;int write=!!(esr&(1u<<6));
    if(!((fsc>=4&&fsc<=7)||(fsc>=12&&fsc<=15)))return 0;
    struct vp_slot *v=&arena[p][j];
    if(!(v->perm&VP_R)||(write&&!(v->perm&VP_W)))return 0;
    if(!v->frame){unsigned f=frame_new();if(!f)return 0;v->frame=f;replace_page(p,j,slot_desc(v));demand_faults++;}
    else if(write&&v->cow){unsigned old=v->frame;if(pool.refs[old-1]>1){unsigned f=frame_new();if(!f)return 0;memcpy(vp_address(&pool,f),vp_address(&pool,old),VP_SIZE);v->frame=f;v->cow=0;replace_page(p,j,slot_desc(v));frame_drop(old);}else{v->cow=0;replace_page(p,j,slot_desc(v));}cow_faults++;}
    else { /* A sibling may have resolved a fault while this CPU waited on the lock. */
        invalidate_va(vp_va(j));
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
static void release_extended(unsigned p){
    if(!extended_task[p])return;
    for(unsigned j=0;j<NM_EXT_PAGES;j++)if(extended_frames[p][j]){
        uint64_t va=NM_EXT_BASE+(uint64_t)j*NM_PG;
        *pte_at(p,va)=0;invalidate_va(va);frame_drop(extended_frames[p][j]);extended_frames[p][j]=0;
    }
    extended_task[p]=0;
}
static int load_elf(unsigned i,unsigned p,unsigned n,unsigned mode,unsigned peer,const unsigned char *elf,size_t len){
    struct thread *t=&threads[i];uint8_t *perm=elf_plan_scratch;uint64_t entry;unsigned ext;
    if(nm_elf_profile(elf,len,perm,&entry,&ext))return -1;
    if(n&&(ext||extended_task[p]))return -1;
    if(ext){unsigned needed=0;for(unsigned j=0;j<NM_EXT_PAGES;j++)needed+=!!perm[j];if(needed>vp_free_count(&pool))return -12;}
    memset(t,0,sizeof(*t));memset(stacks[i],0,sizeof(stacks[i]));
    if(!n){
        if(extended_task[p])release_extended(p);
        memset(images[p],0,sizeof(images[p]));
        memset(roots[p],0,sizeof(roots[p]));memset(user_l2[p],0,sizeof(user_l2[p]));memset(user_l3[p],0,sizeof(user_l3[p]));
        memset(extended_l3[p],0,sizeof(extended_l3[p]));
        init_gc_window(p);roots[p][0]=kernel_root[0];roots[p][1]=kernel_root[1];roots[p][2]=pa(user_l2[p])|3;user_l2[p][0]=pa(user_l3[p])|3;
        for(unsigned j=0;j<EXT_L2_COUNT;j++)user_l2[p][EXT_L2_FIRST+j]=pa(extended_l3[p][j])|3;
        const NmElf64Ehdr *e=(const void *)elf;const NmElf64Phdr *ph=(const void *)(elf+e->e_phoff);
        extended_task[p]=ext;
        if(ext){
            for(unsigned j=0;j<NM_EXT_PAGES;j++)if(perm[j]){
                unsigned f=frame_new();if(!f)fail("extended ELF preflight");extended_frames[p][j]=f;
                *pte_at(p,NM_EXT_BASE+(uint64_t)j*NM_PG)=user_page(vp_address(&pool,f),perm[j]);
            }
            for(unsigned j=0;j<e->e_phnum;j++)if(ph[j].p_type==NM_PT_LOAD){
                uint64_t va=ph[j].p_vaddr,off=ph[j].p_offset,left=ph[j].p_filesz;
                while(left){unsigned page=(unsigned)((va-NM_EXT_BASE)/NM_PG),in=(unsigned)(va&(NM_PG-1)),k=NM_PG-in;if(left<k)k=(unsigned)left;
                    memcpy((uint8_t*)vp_address(&pool,extended_frames[p][page])+in,elf+off,k);va+=k;off+=k;left-=k;}
            }
            for(unsigned j=0;j<NM_EXT_PAGES;j++)if(perm[j]&NM_X){uint8_t *b=vp_address(&pool,extended_frames[p][j]);for(unsigned k=0;k<NM_PG;k+=64)asm volatile("dc cvau,%0"::"r"(b+k):"memory");}
        }else{
            for(unsigned j=0;j<e->e_phnum;j++)if(ph[j].p_type==NM_PT_LOAD&&ph[j].p_filesz)memcpy(images[p]+ph[j].p_vaddr-NM_BASE,elf+ph[j].p_offset,(size_t)ph[j].p_filesz);
            for(unsigned j=0;j<NM_PAGES;j++)if(perm[j])user_l3[p][j]=user_page(images[p]+j*NM_PG,perm[j]);
            for(unsigned j=0;j<NM_IMAGE;j+=64)asm volatile("dc cvau,%0"::"r"(images[p]+j):"memory");
        }
    }
    if(ext){
        memset(extended_stack[i],0,sizeof(extended_stack[i]));
        for(unsigned j=0;j<NM_EXT_STACK_PAGES;j++)*pte_at(p,NM_EXT_STACK_TOP-(uint64_t)(NM_EXT_STACK_PAGES-j)*NM_PG)=user_page(extended_stack[i]+j*NM_PG,NM_R|NM_W);
        t->ctx.c.sp=NM_EXT_STACK_TOP;
    }else{
        unsigned top=512-n*(NM_STACK_PAGES+1);
        if(top<=NM_PAGES+NM_STACK_PAGES)return -1;
        for(unsigned j=0;j<NM_STACK_PAGES;j++)user_l3[p][top-NM_STACK_PAGES+j]=user_page(stacks[i]+j*NM_PG,NM_R|NM_W);
        t->ctx.c.sp=NM_BASE+(uint64_t)top*NM_PG;
    }
    t->ctx.c.pc=entry;t->ctx.c.pstate=0x340;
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
    unsigned p=sched.thread[i].proc;
    if(extended_task[p]){for(unsigned j=0;j<NM_EXT_STACK_PAGES;j++){uint64_t va=NM_EXT_STACK_TOP-(uint64_t)(NM_EXT_STACK_PAGES-j)*NM_PG;*pte_at(p,va)=0;invalidate_va(va);}return;}
    unsigned top=512-stack_no[i]*(NM_STACK_PAGES+1);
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
    unsigned i,p=pp;for(i=CHILD_FIRST;i<(phase==1?FIXTURE_CHILD_END:PROCESS_CHILD_END);i++)if(sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation!=UINT32_MAX)break;
    if(i==(phase==1?FIXTURE_CHILD_END:PROCESS_CHILD_END))return -11;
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
    if(phase==2 && (fs_pending_close & (UINT64_C(1) << t->proc))) return -11;
    int status=t->state==FAULT?128+VM_SIGSEGV:t->status;unsigned p=t->proc;
    if(t->owner!=-1||t->queued!=-1)fail("reap ownership");
    if(kind==1){if(vm_live[p])return -11;invalidate_asid(p);proc_busy[p]=0;sched.proc[p]=(struct vm_proc){0};waited++;}
    else {if(!vm_live[p]||sched.proc[p].threads<2)fail("join count");sched.proc[p].threads--;joined++;}
    life_close(&life[i]);reset_slot(i,0);return status;
}
static int exec_child(unsigned i){
    unsigned p=sched.thread[i].proc;
    if(i<CHILD_FIRST||life[i].kind!=1||vm_live[p]!=1)return -13;
    for(unsigned j=0;j<VP_SLOTS;j++)if(arena[p][j].perm)unmap_slot(p,j);
    invalidate_asid(p);if(load_image(i,p,0,15,0))fail("exec load");execed++;return 0;
}
static void timer_off(void){bios.timer_stop();}
static void platform_irq_cpu(unsigned cpu){bios.irq_cpu(cpu);}
static void ipi(unsigned mask){bios.ipi(mask);}
static void timer_on_for(uint64_t interval){bios.timer_arm(interval);}
static void timer_on(void) { timer_on_for(quantum); }
#ifndef VM_TARGET_PI

static int qemu_uart_probe(const struct vk_device *device) {
    return device->mmio == QEMU_UART_BASE ? 0 : -19;
}

static int qemu_uart_attach(struct vk_device *device) {
    return bios_devices.serial_bind(device->mmio);
}

static const struct vk_driver qemu_uart_driver = {
    .compatible = "arm,pl011", .kind = VK_SERIAL,
    .probe = qemu_uart_probe, .attach = qemu_uart_attach
};

static int qemu_rtc_probe(const struct vk_device *device) {
    return device->mmio == QEMU_RTC_BASE ? 0 : -19;
}

static int qemu_rtc_attach(struct vk_device *device) {
    int rc=bios_devices.rtc_bind(device->mmio);
    if(!rc)rtc_ready=1;
    return rc;
}

static const struct vk_driver qemu_rtc_driver = {
    .compatible = "arm,pl031", .kind = VK_CLOCK,
    .probe = qemu_rtc_probe, .attach = qemu_rtc_attach
};

static int virtio_block_probe(const struct vk_device *device) {

    return vb_storage.probe(device->mmio);
}

static int virtio_block_attach(struct vk_device *device) {
    int result = vb_storage.attach(&disk.cache.dev,device->mmio,device->irq);
    if (!result) bios_devices.route_irq(device->irq,device->irq_edge);
    return result;
}

static void virtio_block_shutdown(struct vk_device *device) {
    (void)device;
    vb_storage.shutdown();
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
static void net_receive(const uint8_t *frame,unsigned length){
    if(frame)vn_receive(&network,frame,length);
    else network.dropped++;
}
static int virtio_net_probe(const struct vk_device *device){return vb_net.probe(device->mmio);}
static int virtio_net_attach(struct vk_device *device){uint8_t mac[6];int r=vb_net.attach((uintptr_t)device->mmio,mac);if(!r){vn_init(&network,mac,VM_IPV4(10,0,2,15),VM_IPV4(255,255,255,0),VM_IPV4(10,0,2,2),vb_net.send,NULL);puts("[NET] VirtIO Net online; static IPv4 10.0.2.15\n");}return r;}
static void virtio_net_shutdown(struct vk_device *device){(void)device;if(vb_net.shutdown())fail("net shutdown");}
static const struct vk_driver virtio_net_driver={.compatible="virtio,mmio",.kind=VK_NETWORK,.probe=virtio_net_probe,.attach=virtio_net_attach,.shutdown=virtio_net_shutdown};

static int virtio_gpu_probe(const struct vk_device *device){return vb_display.probe(device->mmio);}
static unsigned qemu_width=VG_WIDTH,qemu_height=VG_HEIGHT;
static int qemu_boot_match(const unsigned char *p,const char *s,size_t n){for(size_t i=0;i<n;i++)if(p[i]!=(unsigned char)s[i])return 0;return 1;}
static int virtio_gpu_attach(struct vk_device *device){uint64_t fb=pa(framebuffer);if(fb<board.ram_base||fb>board.ram_base+board.ram_size||VG_BYTES>board.ram_base+board.ram_size-fb)return -22;int r=vb_display.attach((uintptr_t)device->mmio,fb,qemu_width,qemu_height);if(!r){puts("[DISPLAY] VirtIO GPU scanout ");dec(qemu_width);putc('x');dec(qemu_height);puts(" XRGB8888\n");}return r;}
static void virtio_gpu_shutdown(struct vk_device *device){(void)device;if(vb_display.shutdown())fail("graphics shutdown");}
static const struct vk_driver virtio_gpu_driver={.compatible="virtio,mmio",.kind=VK_GRAPHICS,.probe=virtio_gpu_probe,.attach=virtio_gpu_attach,.shutdown=virtio_gpu_shutdown};
static int virtio_input_probe(const struct vk_device *device){return vb_input.probe(device->mmio);}
static int virtio_input_attach(struct vk_device *device){int r=vb_input.attach(device->mmio);if(!r)puts("[INPUT] VirtIO input online\n");return r;}
static void virtio_input_shutdown(struct vk_device *device){if(vb_input.shutdown(device->mmio))fail("input shutdown");}
static int sound_probe(const struct vk_device *d){return vb_audio.probe(d->mmio);}
static int sound_attach(struct vk_device *d){int r=vb_audio.attach((uintptr_t)d->mmio);if(!r)puts("[AUDIO] VirtIO Sound 48000 Hz stereo S16LE\n");else {puts("[AUDIO] Optional device unavailable\n");}return r;}
static void sound_shutdown(struct vk_device *d){(void)d;if(vb_audio.shutdown())puts("[AUDIO] reset failed\n");}
static const struct vk_driver sound_driver={.compatible="virtio,mmio",.kind=VK_AUDIO,.probe=sound_probe,.attach=sound_attach,.shutdown=sound_shutdown};
static const struct vk_driver virtio_input_driver={.compatible="virtio,mmio",.kind=VK_INPUT,.probe=virtio_input_probe,.attach=virtio_input_attach,.shutdown=virtio_input_shutdown};
#endif
static void display_release(unsigned p) {
    if (display_owner != p + 1) return;
    display_owner = 0;
    input_clear();
#ifdef VM_TARGET_PI
    vb_pi_audio.cancel();
    if (__atomic_load_n(&pi_flip, __ATOMIC_RELAXED) == PI_FLIP_COMPLETE)
        __atomic_store_n(&pi_flip, PI_FLIP_IDLE, __ATOMIC_RELEASE);
#endif
}
static void display_poll(void){

#ifndef VM_TARGET_PI
    vb_audio.poll();
    vb_display.service();
    vb_input.poll();
#endif
    if(!display_owner)input_clear();
}
static int net_random(unsigned char *dst,unsigned count){
#ifdef VM_TARGET_PI
    unsigned done=0;for(unsigned tries=0;tries<8&&done<count;tries++){int n=vb_pi_entropy.read(dst+done,count-done);if(n>0)done+=(unsigned)n;else if(n!=-11)return n;}
    return done==count?(int)done:-11;
#else
    return vrng_nonblock(&entropy,dst,count);
#endif
}
static int net_online(void){
#ifdef VM_TARGET_PI
    return network.send!=0;
#else
    return vb_net.online();
#endif
}
static int net_device_poll(void){
#ifndef VM_TARGET_PI
    return vb_net.poll(net_receive);
#else
    return 0;
#endif
}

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
#ifdef VM_TARGET_PI
    if (!dtb || dtb >= PI_RAM_LIMIT || (dtb & 7)) fail("bad Pi DTB address");
    size_t capacity = PI_RAM_LIMIT - dtb;
    if (capacity > QEMU_DTB_LIMIT) capacity = QEMU_DTB_LIMIT;
    if (fdt_open(&view, (const void *)dtb, capacity) ||
        vm_read_tree(&board, &view, pi_register_node))
        fail("bad Pi Device Tree");
#else
    if (dtb < QEMU_RAM_BASE || dtb >= QEMU_RAM_LIMIT || (dtb & 7)) fail("bad DTB address");
    size_t capacity = QEMU_RAM_LIMIT - dtb;
    if (capacity > QEMU_DTB_LIMIT) capacity = QEMU_DTB_LIMIT;
    if (fdt_open(&view, (const void *)dtb, capacity) || qemu_read_tree(&board, &view))
        fail("bad QEMU Device Tree");
#endif
    uint64_t ram_end = board.ram_base + board.ram_size;
    if (dtb >= ram_end || view.total_size > ram_end - dtb ||
        (uintptr_t)__bss_end > ram_end) fail("DTB RAM bounds");

#ifndef VM_TARGET_PI
    struct fdt_cursor desktop_cursor={.view=&view};struct fdt_event desktop_event;int chosen=0;
    while(fdt_next(&desktop_cursor,&desktop_event)>0){
        if(desktop_event.depth!=1)continue;
        if(desktop_event.type==FDT_NODE)chosen=fdt_eq(desktop_event.name,"chosen");
        if(!chosen||desktop_event.type!=FDT_PROPERTY||!fdt_eq(desktop_event.name,"bootargs"))continue;
        /* Boot options are independent tokens, not the entire command line. */
        size_t len=fdt_strlen(desktop_event.data,desktop_event.length);
        if(len==desktop_event.length)continue;
        for(size_t i=0;i<len;){
            while(i<len&&desktop_event.data[i]==' ')i++;
            size_t begin=i;while(i<len&&desktop_event.data[i]!=' ')i++;
            size_t n=i-begin;const unsigned char *opt=desktop_event.data+begin;
            if(n==sizeof("vibemach.desktop=1")-1&&qemu_boot_match(opt,"vibemach.desktop=1",n))desktop_auto=1;
            if(n==sizeof("vibemach.webrelay=1")-1 && qemu_boot_match(opt,"vibemach.webrelay=1",n))vm_web_relay=1;
            const unsigned prefix=sizeof("vibemach.dnsport=")-1;
            if(n>prefix && n<=prefix+5 && qemu_boot_match(opt,"vibemach.dnsport=",prefix)){
                unsigned port=0;
                for(unsigned j=prefix;j<n;j++){
                    if(opt[j]<'0'||opt[j]>'9'){port=0;break;}
                    port=port*10+opt[j]-'0';
                }
                if(port>=1024 && port<=65535)vm_dns_bridge_port=port;
            }
            if(n==sizeof("vibemach.display=720p")-1&&qemu_boot_match(opt,"vibemach.display=720p",n)){qemu_width=1280;qemu_height=720;}
            if(n==sizeof("vibemach.display=768p")-1&&qemu_boot_match(opt,"vibemach.display=768p",n)){qemu_width=1024;qemu_height=768;}
            if(n==sizeof("vibemach.display=1080p")-1&&qemu_boot_match(opt,"vibemach.display=1080p",n)){qemu_width=1920;qemu_height=1080;}
        }
    }
#endif
    physical_memory_init(dtb, view.total_size);
    if (vk_dma_init(&dma_pool, dma_pages, (uintptr_t)dma_pages, sizeof(dma_pages)))
        fail("DMA pool initialization");
#ifdef VM_TARGET_PI
    storage_probe_status = -19;
    vb_pi_entropy.init();
    puts("[PI] PASS Device Tree memory and PL011; RAM MiB=");
    dec((unsigned)(board.ram_size >> 20));
    puts("\n");
    if (!vb_pi_storage.init()) {
        boot_volume.cache.dev = (struct blockdev){
            .sectors = vb_pi_storage.sectors(), .read_sector = vb_pi_storage.read
        };
        unsigned char mbr[512];
        if (!vb_pi_storage.read(0,0,mbr) && !pi_data_slice(mbr,vb_pi_storage.sectors(),&pi_data)) {
            disk.cache.dev=(struct blockdev){.sectors=pi_data.count,.read_sector=pi_data_read,.ctx=&pi_data,
                .write_sector=pi_data_write,.flush=pi_data_flush};
            storage_probe_status=0;
            puts("[PI] SDHOST EXT4 data slice; firmware partition write-protected\n");
        }
    }
    /* Preserve the working firmware-selected scanout at startup.
       Logical desktop remains 1920x1080; forced scanout is explicit. */
    if (vb_pi_display.open(ram_end,pi_boot_option(&view,"vibemach.display=1080p"))) puts("[PI-DISPLAY] firmware scanout unavailable\n");
    else {vb_pi_display.console_service(1);pi_console_usable=1;}
    /* Raw hardware probes can never run during boot / SMP bring-up.
       They are individually opt-in and wait for first visible frame. */
    pi_audio_requested=pi_boot_option(&view,"vibemach.audio=on");
    pi_v3d_requested=pi_boot_option(&view,"vibemach.v3d=on");
    pi_wifi_requested = pi_boot_option(&view, "vibemach.wifi=on");
    desktop_auto = pi_boot_option(&view, "vibemach.desktop=1");
    pi_wall_anchor=now();
    puts("[PI] Early platform ready; optional hardware deferred\n");
#else
    if (vk_add_driver(&board.registry, &qemu_uart_driver) ||
        vk_add_driver(&board.registry, &virtio_block_driver) ||
        vk_add_driver(&board.registry, &virtio_rng_driver) ||
        vk_add_driver(&board.registry, &virtio_net_driver) ||
        vk_add_driver(&board.registry, &virtio_gpu_driver) ||
        vk_add_driver(&board.registry, &virtio_input_driver) ||
        vk_add_driver(&board.registry, &sound_driver) ||
        vk_add_driver(&board.registry, &qemu_rtc_driver)) fail("driver registration");
    storage_probe_status = -19;
    for (unsigned i = 0; i < board.registry.device_count; i++) {
        struct vk_device *device = &board.registry.devices[i];
        int result = vk_attach(&board.registry, device);
        if (device->driver == &virtio_block_driver) storage_probe_status = 0;
        else if (result != -19 && result) {
            if (fdt_eq(device->compatible, "virtio,mmio") && VMMIO((uintptr_t)device->mmio, 8) == 2)
                storage_probe_status = result;
            else if (!(fdt_eq(device->compatible,"virtio,mmio") && VMMIO((uintptr_t)device->mmio,8)==25)) fail("device attach");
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
#endif
}

static int irq_ack(void){
    uint64_t token=0;
    int event=bios.claim(&token);
#ifndef VM_TARGET_PI
    if(vb_storage.online() && event==(int)vb_storage.irq())vb_storage.service(1);
#endif
    bios.complete(token);
    return event;
}

/* WFI can wake on a pending IRQ with PSTATE.I set. IRQ delivery stays
 * masked until the ordinary dispatch bridge restores an EL0 context. */
static int sleep_until_irq(uint64_t interval) {
    timer_on_for(interval);
    bios.idle();
    int id = irq_ack();
    timer_off();
    return id;
}

#ifdef VM_TARGET_PI
uint32_t hal_get_time_us(void) {
    uint64_t counter = now();
    return (uint32_t)((counter / frequency) * 1000000 +
                      (counter % frequency) * 1000000 / frequency);
}

void sleep_ms(uint32_t ms) {
    static int usb_yielding;
    uint64_t start = now();
    uint64_t limit = ((uint64_t)ms * frequency + 999) / 1000;
    for (uint64_t elapsed = 0; elapsed < limit; elapsed = now() - start) {
        uint64_t next = limit - elapsed;
        sleep_until_irq(next < quantum ? next : quantum);
        if (pi_wifi_busy && !usb_yielding) {
            usb_yielding = 1;
            vb_pi_input.service();
            usb_yielding = 0;
        }
    }
}
#endif

/* The filesystem worker runs on the target CPU of the VirtIO SPI. No
 * filesystem or scheduler spinlock is held while a storage BIO is pending. */
#ifndef VM_TARGET_PI
static int fs_block_wait(bio_id id, unsigned char *out) {
    int result = disk.cache.dev.async->reap(0, id, out);
    if (result != -11) return result;
    unsigned in_worker = fs_active;
    __atomic_store_n(&fs_worker_waiting, 1, __ATOMIC_RELEASE);
    vm_unlock(&sched);
    do {
        int irq = sleep_until_irq(quantum);
        if (in_worker) {
            fs_wait_sleeps++;
            if (irq == (int)vb_storage.irq()) fs_wait_irqs++;
        }
        /* Tick wakeups also enforce the queue deadline. */
        vb_storage.service(0);
        result = disk.cache.dev.async->reap(0, id, out);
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
    if (storage_probe_status || !disk.cache.dev.write_sector || disk.cache.dev.sectors != BIO_TEST_SECTORS ||
        vb_sync(BIO_READ, 0, sector, 0)) fail("BIO raw fixture");
    for (unsigned i = 0; i < sizeof(bio_test_mark); i++)
        if (sector[i] != bio_test_mark[i]) fail("BIO raw fixture marker");
}

static void bio_test_finish(void) {
    unsigned char data[BLOCK_SECTOR_SIZE];
    bio_id id;
    struct bio bio = { .op = BIO_READ, .sector = 16 };
    if (vb_sync(BIO_READ, bio.sector, data, 0) != -5) fail("BIO injected EIO");
    if (vb_sync(BIO_READ, 0, data, 0)) fail("BIO recovery after request error");
    bio.sector = 0;
    if (disk.cache.dev.async->submit(0, &bio, &id) || disk.cache.dev.async->abandon(0, id) ||
        disk.cache.dev.async->reap(0, id, data) != -2) fail("BIO abandoned request");
    uint64_t deadline = now() + frequency;
    while (vb_storage.pending()) {
        irq_ack();
        vb_storage.service(0);
        if (now() >= deadline) fail("BIO abandoned DMA drain");
    }
    if (disk.cache.dev.async->reap(0, id, data) != -2 || vb_sync(BIO_FLUSH, 0, 0, 0))
        fail("BIO abandon retirement");
    puts("[BIO] PASS injected EIO, follow-up read, abandoned DMA, flush\n");
}

static void bio_test_timeout(void) {
    /* Queue exactly one request without kicking the device. Exercise the
     * production timer and retirement path with no completion interrupt. */
    unsigned char data[BLOCK_SECTOR_SIZE];
    struct bio bio = { .op = BIO_READ, .sector = 0 };
    bio_id rejected;
    vb_defer(1);
    vm_lock(&sched);
    if (vb_sync(BIO_READ, 0, data, 0) != -110 ||
        disk.cache.dev.async->submit(0, &bio, &rejected) != -5) fail("BIO timeout fence");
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
    if (!async) return; /* Pi SDHOST uses the bounded CPU0 PIO backend. */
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
        bio_id extra[VB_SLOTS], rejected;
        unsigned extra_count = VB_SLOTS - 2 * cpu_count;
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
            vb_storage.notify();
            /* CPU 0 is the only consumer of used entries in this test. */
            if (!vb_storage.pending() && bio_callback_mask == present_cpus) break;
        }
        if (!vb_storage.interrupts()) fail("BIO IRQ was not delivered");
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
    if (vb_sync(BIO_READ, cpu + 1, b, 0)) fail("BIO readback");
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
#else
static void bio_smp_test(unsigned cpu){(void)cpu;}
#endif
/* Only called while locked. RUNNING contexts are never written by another CPU. */
static void enqueue(unsigned i){if(vm_ready(&sched,i))fail("run queue invariant");}
static int64_t pipe_io(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c);
static int64_t socket_io(unsigned i,uint64_t fd,uint64_t request);
static int64_t socket_msg(unsigned i,uint64_t fd,uint64_t request);
static int64_t netfd_io(unsigned i,uint64_t fd,uint64_t request);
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

static int64_t posix_wait(unsigned i,int64_t pid,uint64_t dest,uint64_t options);
static int user_check(unsigned,uint64_t,unsigned,int);
static int prefault_user(unsigned,uint64_t,uint64_t,unsigned,unsigned);
static void user_copy(unsigned,uint64_t,void *,unsigned,int);
static void cancel_slot(unsigned,unsigned);
static void task_futex_remove(unsigned i){
    if(futex_wait_remove(&futex_queue,&pool,futex_pins,i))fail("futex frame lifetime");
}
#include "unix.h"
static void wake(uint64_t tick){
    for(unsigned i=0;i<VM_THREADS;i++){
        struct vm_slot *s=&sched.thread[i];uint64_t *x=threads[i].ctx.c.x;
        if(phase==2)vx_wake(i);
        if(s->state==WAIT){struct vm_msg m;if(!vm_recv(&sched,i,s->wait_port,&m)){x[0]=0;x[1]=m.from;x[2]=m.value;enqueue(i);}
            else if(tick>=s->deadline){x[0]=(uint64_t)-110;enqueue(i);}}
        else if(s->state==PIPE_WAIT&&!fs_active){int64_t r=x[8]==VM_SYS_POSIX_SOCKIO?socket_io(i,x[0],x[1]):x[8]==VM_SYS_POSIX_SOCKMSG?socket_msg(i,x[0],x[1]):x[8]==VM_SYS_NETFD_IO?netfd_io(i,x[0],x[1]):pipe_io(i,x[8],x[0],x[1],x[2]);if(r!=-11){x[0]=(uint64_t)r;enqueue(i);}}
        else if(s->state==PORT_WAIT){int64_t r=x[8]==VM_SYS_EXCEPTION_RECEIVE?exception_receive(i,x[0],x[1]):port_receive(i,x[0],x[1]);if(r!=-11||tick>=s->deadline){x[0]=(uint64_t)(r==-11?-110:r);enqueue(i);}}
        else if(s->state==SLEEP&&tick>=s->deadline){x[0]=0;enqueue(i);}
        else if(s->state==NANO_SLEEP&&now()>=timers[i]->deadline){drop_timer(i);x[0]=0;enqueue(i);}
        else if(s->state==CHILD_EVENT_WAIT&&(s->child_event||tick>=s->deadline)){
            x[0]=s->child_event?VM_SIGCHLD:(uint64_t)-110;
            s->child_event=0;
            enqueue(i);
        }
        else if(s->state==FUTEX_WAIT&&s->deadline!=VM_FUTEX_FOREVER&&tick>=s->deadline){
            task_futex_remove(i);x[0]=(uint64_t)-110;
            enqueue(i);futex_timeouts++;
        }
        else if(s->state==SEM_WAIT&&!vm_sem_take(&syncobj)){x[0]=0;enqueue(i);}
        else if(s->state==JOIN_WAIT){int64_t rc=phase==2&&x[8]==VM_SYS_POSIX_WAIT?posix_wait(i,(int64_t)x[0],x[1],x[2]):collect_child(i,life[i].waiting,s->wait_port);if(rc!=-11){life[i].waiting=0;x[0]=(uint64_t)rc;enqueue(i);}}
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
    if(!n)return 0;if(!user_span(a,n))return -14;
    for(unsigned j=(unsigned)((a-NM_BASE)/NM_PG);j<=(unsigned)((a-NM_BASE+n-1)/NM_PG);j++){
        uint64_t d=page_desc(p,NM_BASE+(uint64_t)j*NM_PG);if((d&3)!=3||!(d&USER)||(write&&(d&RO)))return -14;
    }return 0;
}
/* Validate all pages before prefaulting; no raw user pointers in EL1.
 * This is used by the libc adapter before native I/O into lazy mappings. */
static int prefault_user(unsigned p,uint64_t a,uint64_t n,unsigned write,unsigned cpu){
    if(!n)return 0;
    if(write>1||!user_span(a,n))return -14;
    unsigned first=(unsigned)((a-NM_BASE)/NM_PG),last=(unsigned)((a-NM_BASE+n-1)/NM_PG);
    for(unsigned j=first;j<=last;j++){
        uint64_t d=page_desc(p,NM_BASE+(uint64_t)j*NM_PG);
        if((d&3)==3&&(d&USER)&&(!write||!(d&RO)))continue;
        unsigned slot,count;if(vp_range(NM_BASE+(uint64_t)j*NM_PG,NM_PG,&slot,&count))return -14;
        struct vp_slot *v=&arena[p][slot];
        if(!(v->perm&VP_R)||(write&&!(v->perm&VP_W)))return -14;
    }
    for(unsigned j=first;j<=last;j++){
        uint64_t d=page_desc(p,NM_BASE+(uint64_t)j*NM_PG);
        if((d&3)==3&&(d&USER)&&(!write||!(d&RO)))continue;
        uint64_t esr=(UINT64_C(0x24)<<26)|(write?(1u<<6):0)|4;
        if(!resolve_fault(p,NM_BASE+(uint64_t)j*NM_PG,esr,cpu))return -12;
    }
    return user_check(p,a,(unsigned)n,(int)write);
}
static void user_copy(unsigned p,uint64_t a,void *buf,unsigned n,int out){
    unsigned char *b=buf;while(n){unsigned j=(unsigned)((a-NM_BASE)/NM_PG),off=(unsigned)(a&(NM_PG-1)),k=NM_PG-off;if(k>n)k=n;
        void *v=(void *)(uintptr_t)((page_desc(p,NM_BASE+(uint64_t)j*NM_PG)&0x0000fffffffff000ULL)+off);
        if(out)memcpy(v,b,k);else memcpy(b,v,k);a+=k;b+=k;n-=k;
    }
}
static unsigned futex_wake_key(unsigned proc,uint64_t addr,unsigned limit){
    unsigned count=0;
    while(count<limit){
        int woken=futex_pop(&futex_queue,proc,addr);
        if(woken<0)break;
        task_futex_remove((unsigned)woken);
        struct vm_slot *waiter=&sched.thread[woken];if(waiter->state!=FUTEX_WAIT)fail("futex wait state");
        threads[woken].ctx.c.x[0]=0;enqueue((unsigned)woken);
        if(waiter->state==READY)ipi(waiter->affinity&present_cpus);count++;
    }
    futex_wakeups+=count;return count;
}
static enum vm_state futex_svc(unsigned thread, uint64_t tick) {
    struct vm_slot *slot=&sched.thread[thread];uint64_t *x=threads[thread].ctx.c.x;
    uint64_t addr=x[0];unsigned proc=slot->proc;
    int64_t result;struct vm_futex_key key;unsigned first,count;
    if(x[8]==VM_SYS_FUTEX_REQUEUE_PRIVATE){
        uint64_t target=x[1];unsigned wake_count=(uint32_t)x[2],move_count=(uint32_t)(x[2]>>32);
        if((addr&3)||(target&3)||addr==target||wake_count>INT32_MAX||move_count>INT32_MAX)result=-22;
        else if(user_check(proc,addr,4,0)||user_check(proc,target,4,0))result=-14;
        else{
            unsigned woken=futex_wake_key(proc,addr,wake_count);
            result=(int64_t)woken+futex_requeue_private(&futex_queue,proc,addr,target,move_count);
        }
        x[0]=(uint64_t)result;return READY;
    }
    const struct vp_slot *page=0;
    if(addr&3)result=-22;
    else if(user_check(proc,addr,sizeof(uint32_t),0))result=-14;
    else {
        unsigned is_shared=x[8]==VM_SYS_FUTEX_WAIT_LOCAL||x[8]==VM_SYS_FUTEX_WAKE_LOCAL;
        if(!vp_range(addr&~(uint64_t)(VP_SIZE-1),VP_SIZE,&first,&count))page=&arena[proc][first];
        result=futex_key(proc,addr,is_shared,page,&key);
        if(!result&&(x[8]==VM_SYS_FUTEX_WAIT||x[8]==VM_SYS_FUTEX_WAIT_LOCAL)){
            uintptr_t phys=page_desc(proc,addr)&UINT64_C(0x0000fffffffff000);
            const uint32_t *word=(const uint32_t *)(phys+(addr&(NM_PG-1)));
            if(x[1]>UINT32_MAX||(x[2]!=VM_FUTEX_FOREVER&&x[2]>=UINT64_MAX-tick))result=-22;
            else if(__atomic_load_n(word,__ATOMIC_ACQUIRE)!=(uint32_t)x[1])result=-11;
            else if(!x[2])result=-110;
            else{
                result=futex_wait_pin(&futex_queue,&pool,futex_pins,thread,key);
                if(!result){slot->deadline=x[2]==VM_FUTEX_FOREVER?VM_FUTEX_FOREVER:tick+x[2];return FUTEX_WAIT;}
            }
        }else if(!result)result=x[1]>INT32_MAX?-22:(int64_t)futex_wake_key(key.process,key.address,(unsigned)x[1]);
    }
    x[0]=(uint64_t)result;return READY;
}

static void thread_clear_tid(unsigned i){
    unsigned p=sched.thread[i].proc;uint64_t addr=clear_tid[i];clear_tid[i]=0;
    if(!addr||(addr&3)||user_check(p,addr,4,1))return;
    uintptr_t phys=(page_desc(p,addr)&UINT64_C(0x0000fffffffff000))+(addr&(NM_PG-1));
    __atomic_store_n((uint32_t*)phys,0,__ATOMIC_RELEASE);
    futex_wake_key(p,addr,INT32_MAX);
    unsigned first,count;struct vm_futex_key key;
    if(!vp_range(addr&~(uint64_t)(VP_SIZE-1),VP_SIZE,&first,&count)&&
       !futex_key(p,addr,1,&arena[p][first],&key)&&key.frame)
        futex_wake_key(key.process,key.address,INT32_MAX);
}
static int64_t thread_clone(unsigned caller,uint64_t ptr,unsigned cpu){
    unsigned p=sched.thread[caller].proc,i;
    if(group_exiting[p])return -11;
    struct vm_thread_launch r;
    if(user_check(p,ptr,sizeof(r),0))return -14;user_copy(p,ptr,&r,sizeof(r),0);
    if(r.flags!=VM_THREAD_CLONE_FLAGS||r.stack%16||r.ptid%4||r.ctid%4||!r.tls||!r.ptid||!r.ctid)return -22;
    if(!vx_text(p,r.entry)||!vx_text(p,r.return_pc)||r.stack<16||
       user_check(p,r.tls,sizeof(uint64_t),0)||prefault_user(p,r.stack-16,16,1,cpu)||
       prefault_user(p,r.ptid,4,1,cpu)||prefault_user(p,r.ctid,4,1,cpu))return -14;
    /* Separate process leader and pthread slot ranges; legacy low slots remain valid. */
    for(i=1;i<VM_THREADS;i++)if((i<CHILD_FIRST||i>=PROCESS_CHILD_END)&&sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation<(INT32_MAX-VM_TID_BASE-VM_THREADS)/VM_THREADS)break;
    if(i==VM_THREADS)return -11;
    unsigned leader=proc_leader(p);if(leader==VM_THREADS)return -3;
    if(life_open(&life[i],leader,2))return -11;
    reset_slot(i,p);memset(&threads[i],0,sizeof(threads[i]));
    unsigned tid=VM_TID_BASE+life[i].generation*VM_THREADS+i;
    posix_tid[i]=tid;clear_tid[i]=r.ctid;
    threads[i].ctx.c.pc=r.entry;threads[i].ctx.c.sp=r.stack;threads[i].ctx.c.pstate=0x340;
    threads[i].ctx.c.x[0]=r.arg;threads[i].ctx.c.x[30]=r.return_pc;threads[i].ctx.tls=r.tls;
    vx_clone(i,caller);vx[i].alt=(struct vx_stack){.flags=2};
    user_copy(p,r.ptid,&tid,4,1);vm_live[p]++;sched.proc[p].threads++;
    enqueue(i);ipi(present_cpus);return tid;
}
static void thread_exit_group(unsigned caller,unsigned status,unsigned sig){
    unsigned p=sched.thread[caller].proc;
    if(!group_exiting[p]){group_exiting[p]=1;group_status[p]=status&255;group_signal[p]=sig;}
    for(unsigned j=0;j<VM_THREADS;j++){
        if(j==caller||sched.thread[j].proc!=p||sched.thread[j].state==FREE||sched.thread[j].state==DONE||sched.thread[j].state==FAULT)continue;
        if(j!=proc_leader(p)&&!is_posix_worker(j))continue;
        cancel_slot(j,sig?sig:VM_SIGKILL);
    }
}
static int thread_signal(unsigned caller,uint64_t pid,uint64_t tid,uint64_t sig){
    unsigned p=sched.thread[caller].proc;
    if(pid!=p+1||tid>INT32_MAX||sig>64)return sig>64?-22:-3;
    for(unsigned j=0;j<VM_THREADS;j++)if((j==proc_leader(p)||is_posix_worker(j))&&sched.thread[j].proc==p&&
        sched.thread[j].state!=FREE&&sched.thread[j].state!=DONE&&sched.thread[j].state!=FAULT&&thread_tid(j)==tid){
        return sig?vx_queue(j,(unsigned)sig,p+1,-6,0):0;
    }
    return -3;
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
static void launch_stack(unsigned i){uint64_t sp;unsigned ext=extended_task[sched.thread[i].proc];if(vm_launch_stack(ext?extended_stack[i]:stacks[i],ext?sizeof(extended_stack[i]):sizeof(stacks[i]),threads[i].ctx.c.sp,&launch_data,&sp))fail("launch stack");threads[i].ctx.c.sp=sp;}
static int user_path_mode(unsigned p,uint64_t a,char out[VF_PATH],unsigned follow,unsigned missing){char input[VF_PATH];int rc=user_string(p,a,input);return rc?rc:vf_resolve(&vfs,cwd[p][0]?cwd[p]:"/",input,follow,missing,out);}
static int user_path(unsigned p,uint64_t a,char b[VF_PATH]){return user_path_mode(p,a,b,1,0);}
static int cwd_below(const char *base,const char *path){unsigned n=0;while(base[n]&&base[n]==path[n])n++;return !base[n]&&(!path[n]||path[n]=='/');}
static void stdio_open(unsigned p){vf_copy(cwd[p],"/");memset(&fds[p],0,sizeof(fds[p]));for(unsigned f=0;f<3;f++)if(vf_open(&vfs,&fds[p],"/dev/console",f?VF_WRITE:VF_READ)!=(int)f)fail("stdio");}
static void stdio_inherit(unsigned pp,unsigned p){
    memset(&fds[p],0,sizeof(fds[p]));
    for(unsigned f=0;f<3;f++){
        if(!fds[pp].fd[f].node)continue;
        int rc=pf_dup(&posix_fds,&services,&fds[pp],&fds[p],pp,p,f,f,0);
        if(rc<0)fail("spawn stdio inheritance");
    }
}
static int file_permission(unsigned,unsigned);
static int file_elf(unsigned i,unsigned p,const struct vf_node *v){if(v->type!=VF_REG)return -8;return load_elf(i,p,0,0,i+1,v->data,v->size)?-8:0;}
static int64_t spawn_file(unsigned caller,const char *path,uint64_t output,uint64_t port,unsigned pty,uint64_t request,struct vm_spawn_plan *plan){
    unsigned pp=sched.thread[caller].proc;
    unsigned parent=plan?proc_leader(pp):caller;
    if(parent==VM_THREADS||!parent_ok(parent)||group_exiting[pp])return -13;
    if(!(proc_caps[pp]&VM_CAP_SPAWN))return -13;
    int launch_rc=launch_request(pp,request,path);if(launch_rc)return launch_rc;if(plan&&launch_data.flags)return -22;
    struct vf_fd *redirect=0;if(output!=UINT64_MAX){if(output>=VF_FDS)return -9;redirect=vf_get(&fds[pp],(unsigned)output,pty?VF_READ|VF_WRITE:VF_WRITE);
        if(!redirect||(pty?(!sv_ispty(redirect->node)||sv_pty_side(redirect->node)!=1):(!sv_ispipe(redirect->node)||redirect->flags!=VF_WRITE)))return -9;}
    else if(pty)return -9;
    if(port){
        struct sv_name *name=sv_lookup_name(&services.names,pp,port);
        if(!sv_get_port(&services.names,name))return -3;
        if(!(name->rights&SV_RECEIVE))return -13;
    }
    if(!parent_ok(parent))return -13;
    int idx=vf_lookup(&vfs,path);if(idx<0)return idx;
    const struct vf_node *v=&vfs.node[idx];uint8_t *perm=elf_plan_scratch;uint64_t entry;unsigned ext;
    if(v->type!=VF_REG)return -8;
    int access=file_permission((unsigned)idx,VF_READ);if(access)return access;
    const unsigned char *data=v->data;
    if(disk.inode[idx]){if(txn.failed)return -5;if(v->size>sizeof(disk_elf))return -27;int rc=storage_read(&disk,(unsigned)idx,0,disk_elf,v->size);if(rc)return rc;data=disk_elf;}
    if (!data) return -8;
    if(nm_elf_profile(data,v->size,perm,&entry,&ext))return -8;
    if(ext){unsigned needed=0;for(unsigned j=0;j<NM_EXT_PAGES;j++)needed+=!!perm[j];if(needed>vp_free_count(&pool))return -12;}
    /* A deferred read may have been interrupted by the parent's cancel. */
    if (sched.thread[caller].cancelled||group_exiting[pp]) return -4;
    if(!(proc_caps[pp]&VM_CAP_SPAWN))return -13;
    unsigned i,p;for(i=CHILD_FIRST;i<PROCESS_CHILD_END;i++)if(sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation!=UINT32_MAX)break;
    for(p=PROC_FIRST;p<VM_PROCS;p++)if(!proc_busy[p])break;
    if(i==PROCESS_CHILD_END||p==VM_PROCS)return -11;if(life_open(&life[i],parent,1))return -11;
    int64_t child_port = port ? sv_port_grant(&services,pp,p,port) : 0;
    if (child_port < 0) { life_close(&life[i]); return child_port; }
    reset_slot(i,p);proc_busy[p]=1;sched.proc[p]=(struct vm_proc){.threads=1};vm_live[p]=1;group_exiting[p]=group_signal[p]=group_status[p]=0;clear_tid[i]=0;posix_tid[i]=0;invalidate_asid(p);
    if(plan){
        vx_reset_process(p);vx_clone(i,caller);vx_exec(i);
        vx[i].action[13]=(struct vx_action){0}; /* SIGPIPE default */
        if(plan->flags&VM_SPAWN_NEW_GROUP){vx[i].pgid=p+1;vx[i].blocked|=VX_BIT(22);} /* SIGTTOU */
        life[i].die_with_parent=!!(plan->flags&VM_SPAWN_DIE_WITH_PARENT);
    }else{
        vx_new(i);
        unsigned inherit_session=0;
        for(unsigned f=0;f<3;f++)if(fds[pp].fd[f].node&&sv_ispty(fds[pp].fd[f].node))inherit_session=1;
        if(!pty&&inherit_session){unsigned parent_leader=proc_leader(pp);if(parent_leader<VM_THREADS){vx[i].sid=vx[parent_leader].sid;vx[i].pgid=vx[parent_leader].pgid;}}
    }
    if(load_elf(i,p,0,0,i+1,data,v->size))fail("file ELF load");
    launch_stack(i);proc_caps[p]=proc_caps[pp];proc_umask[p]=proc_umask[pp];
    if(plan){
        memset(&fds[p],0,sizeof(fds[p]));
        spawn_plan_install(plan,&posix_fds,&fds[p],p);
    }else stdio_inherit(pp,p);
    vf_copy(cwd[p],cwd[pp]);
    if(redirect){
        if(pty){for(unsigned f=0;f<3;f++){pf_close(&posix_fds,&services,&fds[p],p,f);if(sv_pty_dup(&services,redirect,&fds[p].fd[f],f?VF_WRITE:VF_READ))fail("pty redirect");}}
        else{pf_close(&posix_fds,&services,&fds[p],p,1);if(sv_dup_writer(&services,redirect,&fds[p].fd[1]))fail("pipe redirect");}
        if(pty){struct sv_pty *q=sv_pty_get(&services,redirect->node);if(q){q->sid=vx[i].sid;q->fg_pgid=vx[i].pgid;}}
    }
    threads[i].ctx.c.x[0]=(uint64_t)child_port;
    if(launch_data.flags&VM_LAUNCH_SUSPENDED)sched.thread[i].suspended=1;
    enqueue(i);return plan?(int64_t)(p+1):(int64_t)life_handle(&life[i],i);
}
/* All FD and VM mutation is serialized by the FS worker. Hold descriptors
 * before any storage_wait releases the scheduler lock. */
static int64_t spawn_explicit(unsigned caller,uint64_t path_ptr,uint64_t launch_ptr,uint64_t fds_ptr){
    unsigned proc=sched.thread[caller].proc;
    if(!(proc_caps[proc]&VM_CAP_SPAWN)||group_exiting[proc])return -13;
    if(!launch_ptr||user_check(proc,fds_ptr,sizeof(spawn_request),0))return -14;
    user_copy(proc,fds_ptr,&spawn_request,sizeof(spawn_request),0);
    char path[VF_PATH];int rc=user_path(proc,path_ptr,path);if(rc)return rc;
    rc=spawn_plan_capture(&spawn_plan,&posix_fds,&services,&fds[proc],proc,&spawn_request);if(rc)return rc;
    int64_t result=spawn_file(caller,path,UINT64_MAX,0,0,launch_ptr,&spawn_plan);
    spawn_plan_drop(&spawn_plan,&posix_fds,&services);
    return result;
}
/* Production process cloning, single-thread address spaces only.
 * Eager independent copies of private pages; explicitly shared native mappings
 * are rejected instead of silently changing their sharing semantics. */
static int64_t posix_fork(unsigned parent){
    unsigned pp=sched.thread[parent].proc,i,p,needed=0;
    if(!parent_ok(parent)||!(proc_caps[pp]&VM_CAP_SPAWN))return -13;
    if(vm_live[pp]!=1||stack_no[parent])return -95;
    for(unsigned j=0;j<VP_SLOTS;j++){
        if(arena[pp][j].shared){if(!arena[pp][j].frame||pool.refs[arena[pp][j].frame-1]>=VP_RESERVED-1)return -23;continue;}
        if(arena[pp][j].max_perm||(arena[pp][j].frame&&!arena[pp][j].cow&&pool.refs[arena[pp][j].frame-1]>1))return -95;
        needed+=!!arena[pp][j].frame;
    }
    for(unsigned j=0;j<NM_EXT_PAGES;j++)needed+=!!extended_frames[pp][j];
    if(needed>vp_free_count(&pool))return -12;
    for(i=CHILD_FIRST;i<PROCESS_CHILD_END;i++)if(sched.thread[i].state==FREE&&!life[i].kind&&life[i].generation!=UINT32_MAX)break;
    for(p=PROC_FIRST;p<VM_PROCS;p++)if(!proc_busy[p])break;
    if(i==PROCESS_CHILD_END||p==VM_PROCS)return -11;
    /* Reserve shared open-file descriptions before committing a child. */
    for(unsigned f=0;f<VF_FDS;f++)if(fds[pp].fd[f].node&&!pf_get(&posix_fds,&fds[pp],pp,f))return -23;
    if(life_open(&life[i],parent,1))return -11;
    reset_slot(i,p);proc_busy[p]=1;sched.proc[p]=(struct vm_proc){.threads=1};vm_live[p]=1;group_exiting[p]=group_signal[p]=group_status[p]=0;clear_tid[i]=0;posix_tid[i]=0;
    invalidate_asid(p);
    memset(roots[p],0,sizeof(roots[p]));memset(user_l2[p],0,sizeof(user_l2[p]));
    memset(user_l3[p],0,sizeof(user_l3[p]));memset(extended_l3[p],0,sizeof(extended_l3[p]));
    init_gc_window(p);roots[p][0]=kernel_root[0];roots[p][1]=kernel_root[1];roots[p][2]=pa(user_l2[p])|3;user_l2[p][0]=pa(user_l3[p])|3;
    for(unsigned j=0;j<EXT_L2_COUNT;j++)user_l2[p][EXT_L2_FIRST+j]=pa(extended_l3[p][j])|3;
    extended_task[p]=extended_task[pp];
    const uint64_t phys_mask=UINT64_C(0x0000fffffffff000);
    if(extended_task[p]){
        for(unsigned j=0;j<NM_EXT_PAGES;j++)if(extended_frames[pp][j]){
            unsigned f=frame_new();if(!f)fail("fork image preflight");
            extended_frames[p][j]=f;uint8_t *b=vp_address(&pool,f);
            memcpy(b,vp_address(&pool,extended_frames[pp][j]),NM_PG);
            uint64_t va=NM_EXT_BASE+(uint64_t)j*NM_PG,d=page_desc(pp,va);
            *pte_at(p,va)=(d&~phys_mask)|pa(b);
            if(!(d&UXN))for(unsigned k=0;k<NM_PG;k+=64)asm volatile("dc cvau,%0"::"r"(b+k):"memory");
        }
        memcpy(extended_stack[i],extended_stack[parent],sizeof(extended_stack[i]));
        for(unsigned j=0;j<NM_EXT_STACK_PAGES;j++)*pte_at(p,NM_EXT_STACK_TOP-(uint64_t)(NM_EXT_STACK_PAGES-j)*NM_PG)=user_page(extended_stack[i]+j*NM_PG,NM_R|NM_W);
    }else{
        memcpy(images[p],images[pp],NM_IMAGE);memcpy(stacks[i],stacks[parent],sizeof(stacks[i]));
        for(unsigned j=0;j<NM_PAGES;j++)if(user_l3[pp][j])user_l3[p][j]=(user_l3[pp][j]&~phys_mask)|pa(images[p]+j*NM_PG);
        for(unsigned j=0;j<NM_STACK_PAGES;j++)user_l3[p][512-NM_STACK_PAGES+j]=user_page(stacks[i]+j*NM_PG,NM_R|NM_W);
        for(unsigned j=0;j<NM_IMAGE;j+=64)asm volatile("dc cvau,%0"::"r"(images[p]+j):"memory");
    }
    for(unsigned j=0;j<VP_SLOTS;j++)if(arena[pp][j].perm){
        struct vp_slot v=arena[pp][j];
        if(v.shared){if(vp_ref(&pool,v.frame))fail("fork shared preflight");}
        else if(v.frame){unsigned f=frame_new();if(!f)fail("fork arena preflight");memcpy(vp_address(&pool,f),vp_address(&pool,v.frame),VP_SIZE);v.frame=f;v.cow=0;}
        arena[p][j]=v;*pte_at(p,vp_va(j))=slot_desc(&arena[p][j]);
    }
    for(unsigned f=0;f<VF_FDS;f++)if(fds[pp].fd[f].node){
        if(pf_dup(&posix_fds,&services,&fds[pp],&fds[p],pp,p,f,f,posix_fds.slots[pp][f].cloexec)<0)fail("fork fd preflight");
    }
    vf_copy(cwd[p],cwd[pp]);proc_caps[p]=proc_caps[pp];proc_umask[p]=proc_umask[pp];stack_no[i]=0;
    vx_reset_process(p);vx_clone(i,parent);memset(&threads[i],0,sizeof(threads[i]));threads[i].ctx=threads[parent].ctx;threads[i].ctx.c.x[0]=0;
    asm volatile("dsb ish; ic ialluis; dsb ish; isb":::"memory");enqueue(i);return p+1;
}
/* Validate and read the complete executable and launch request before replacing
 * the old image. Failed exec retains all mappings, descriptors and arguments. */
static int64_t posix_exec(unsigned i,uint64_t address,uint64_t request){
    unsigned p=sched.thread[i].proc;
    if(!parent_ok(i)||!(proc_caps[p]&VM_CAP_SPAWN))return -13;
    if(vm_live[p]!=1||stack_no[i])return -95;
    char path[VF_PATH];int rc=user_path(p,address,path);if(rc)return rc;
    rc=launch_request(p,request,path);if(rc)return rc;if(launch_data.flags)return -22;
    int idx=vf_lookup(&vfs,path);if(idx<0)return idx;
    const struct vf_node *v=&vfs.node[idx];if(v->type!=VF_REG)return -8;
    int access=file_permission((unsigned)idx,VF_READ);if(access)return access;
    const unsigned char *data=v->data;
    if(disk.inode[idx]){
        if(txn.failed)return -5;if(v->size>sizeof(disk_elf))return -27;
        rc=storage_read(&disk,(unsigned)idx,0,disk_elf,v->size);if(rc)return rc;data=disk_elf;
    }
    if(!data)return -8;uint8_t *perm=elf_plan_scratch;uint64_t entry;unsigned ext;
    if(nm_elf_profile(data,v->size,perm,&entry,&ext))return -8;
    if(ext){unsigned needed=0;for(unsigned j=0;j<NM_EXT_PAGES;j++)needed+=!!perm[j];if(needed>vp_free_count(&pool))return -12;}
    if(sched.thread[i].cancelled)return -4;
    clear_stack(i);reap_arena(p);release_extended(p);invalidate_asid(p);
    if(load_elf(i,p,0,0,i+1,data,v->size))fail("exec validated image");
    launch_stack(i);clear_tid[i]=0;vx_exec(i);pf_exec(&posix_fds,&services,&fds[p],p);
    return 0;
}
static int64_t posix_wait(unsigned i,int64_t pid,uint64_t dest,uint64_t options){
    if(pid>0&&pid>VM_PROCS)return -10;
    if(pid<-(int64_t)VM_PROCS)return -10;
    if(options&~UINT64_C(11))return -95;
    unsigned p=sched.thread[i].proc,owner=proc_leader(p);
    if(owner==VM_THREADS)return -10;
    if(dest&&user_check(p,dest,sizeof(int),1))return -14;
    unsigned any=0;
    for(unsigned j=CHILD_FIRST;j<VM_THREADS;j++){
        struct vm_slot *slot=&sched.thread[j];
        if(life[j].kind!=1||life[j].orphan||life[j].owner!=owner||(pid>0&&(uint64_t)pid!=slot->proc+1u)||(pid==0&&vx[j].pgid!=vx[owner].pgid)||(pid<-1&&vx[j].pgid!=(unsigned)-pid))continue;
        any=1;unsigned child=slot->proc+1,signal=slot->state==FAULT?vx_fault_sig(j):slot->cancelled;
        if(slot->state!=DONE&&slot->state!=FAULT){
            int event=0;
            if((options&2)&&vx[j].stop_event){event=(int)(vx[j].stop_event<<8)|127;vx[j].stop_event=0;}
            else if((options&8)&&vx[j].continued){event=65535;vx[j].continued=0;}
            if(event){if(dest)user_copy(p,dest,&event,sizeof(event),1);return child;}
        }
        int64_t r=collect_child(owner,life_handle(&life[j],j),1);
        if(r==-11)continue;if(r<0)return r;
        int status=signal?(int)(signal&127u):(int)((r&255)<<8);
        if(dest)user_copy(p,dest,&status,sizeof(status),1);return child;
    }
    return !any?-10:(options&1)?0:-11;
}
static int netfd_access(unsigned proc){
    if(!(proc_caps[proc]&VM_CAP_NETWORK))return -13;
    if(!net_online())return -19;
    return 0;
}
static int64_t netfd_data(unsigned p,struct nf_socket *f,uint64_t address,uint64_t length,unsigned direction,unsigned flags,struct vm_net_addr *peer,unsigned has_peer,unsigned *result_flags){
    int rc=netfd_access(p);if(rc)return rc;
    if(direction>VM_SOCK_SEND||length>VM_SOCKET_IO_MAX)return -22;
    unsigned allowed=VM_MSG_DONTWAIT|(direction==VM_SOCK_RECV?VM_MSG_PEEK:VM_MSG_NOSIGNAL);
    if(flags&~allowed)return -95;
    if(f->type==2&&direction==VM_SOCK_SEND&&length>VM_UDP_MAX)return -90;
    /* Calls are serialized by the scheduler lock. A fixed scratch buffer
     * avoids growing the 16 KiB per-CPU kernel stacks. UDP/datagram and TCP
     * sends remain capped at 1200 bytes; only TCP FD reads use 4 KiB. */
    static uint8_t bytes[VM_SOCKET_IO_MAX];
    unsigned n=(unsigned)length;
    unsigned limit=f->type==1&&direction==VM_SOCK_RECV?VM_SOCKET_IO_MAX:VM_UDP_MAX;
    if(n>limit)n=limit;
    if(n&&user_check(p,address,n,direction==VM_SOCK_RECV))return -14;
    if(direction==VM_SOCK_SEND&&n)user_copy(p,address,bytes,n,0);
    rc=nf_io(f,&network,bytes,n,direction,flags,peer,has_peer,result_flags);
    if(rc>0&&direction==VM_SOCK_RECV)user_copy(p,address,bytes,(unsigned)rc,1);
    return rc;
}
static int64_t netfd_io(unsigned i,uint64_t fd,uint64_t request){
    unsigned p=sched.thread[i].proc;
    struct vf_fd *d=fd<VF_FDS?vf_get(&fds[p],(unsigned)fd,0):0;if(!d)return -9;
    struct nf_socket *f=sv_netfd_get(&services,d->node);if(!f)return -88;
    struct vm_net_io r;
    if(user_check(p,request,sizeof(r),1))return -14;user_copy(p,request,&r,sizeof(r),0);
    if(r.result_flags||r.has_peer>1||r.peer.reserved)return -22;
    int64_t rc=netfd_data(p,f,r.address,r.length,r.direction,r.flags,&r.peer,r.has_peer,&r.result_flags);
    if(rc>=0&&r.direction==VM_SOCK_RECV)user_copy(p,request,&r,sizeof(r),1);
    return rc;
}
static uint64_t notify_now(void){
    struct vm_time t=vm_time_from_ticks(now()-epoch,(uint32_t)frequency,0);
    return t.seconds*ND_NS+t.nanoseconds;
}
static int64_t notify_io(unsigned p,struct nd_object *nd,uint64_t op,uint64_t b,uint64_t c){
    uint64_t value;
    if(c<8)return -22;
    if(user_check(p,b,8,op==42))return -14;
    if(op==43){user_copy(p,b,&value,8,0);return nd_write(nd,value);}
    int r=nd_read(nd,notify_now(),&value);if(r==8)user_copy(p,b,&value,8,1);return r;
}
static int64_t notify_control(unsigned p,unsigned op,uint64_t a,uint64_t b,uint64_t c){
    if(op==VM_SYS_EVENTFD||op==VM_SYS_TIMERFD){
        unsigned event=op==VM_SYS_EVENTFD;
        uint64_t allowed=VM_O_CLOEXEC|VM_O_NONBLOCK;
        if(b&~allowed||c>1||(!event&&(a||c))||a>UINT32_MAX)return -22;
        int fd=sv_notify_new(&services,&fds[p],event?ND_EVENT:ND_TIMER,a,(unsigned)c);
        if(fd<0)return fd;
        struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)fd);if(!o)fail("notify description");
        o->nonblock=!!(b&VM_O_NONBLOCK);posix_fds.slots[p][fd].cloexec=!!(b&VM_O_CLOEXEC);return fd;
    }
    struct vf_fd *f=a<VF_FDS?vf_get(&fds[p],(unsigned)a,0):0;
    if(!f)return -9;
    struct nd_object *nd=sv_notify_get(&services,f->node);
    if(!nd||nd->kind!=ND_TIMER)return -22;
    if(op==VM_SYS_TIMERFD_GET){
        struct vm_timer_spec out;if(user_check(p,b,sizeof(out),1))return -14;
        nd_get(nd,notify_now(),&out);user_copy(p,b,&out,sizeof(out),1);return 0;
    }
    /* set request carries input, optional output and flags, all checked before mutation */
    struct {uint64_t input,output,flags;} req;
    struct vm_timer_spec in,out;
    if(user_check(p,b,sizeof(req),0))return -14;user_copy(p,b,&req,sizeof(req),0);
    if(req.flags>VM_TIMER_ABSTIME)return -22;
    if(user_check(p,req.input,sizeof(in),0)||(req.output&&user_check(p,req.output,sizeof(out),1)))return -14;
    user_copy(p,req.input,&in,sizeof(in),0);
    int rc=nd_set(nd,notify_now(),(unsigned)req.flags,&in,req.output?&out:0);
    if(!rc&&req.output)user_copy(p,req.output,&out,sizeof(out),1);return rc;
}
static int64_t pipe_io(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c){
    unsigned p=sched.thread[i].proc;if(a>=VF_FDS)return -9;struct vf_fd *d=vf_get(&fds[p],(unsigned)a,op==42?VF_READ:VF_WRITE);if(!d)return -9;if(!sv_isstream(d->node))return -9;struct nd_object *nd=sv_notify_get(&services,d->node);if(nd)return notify_io(p,nd,op,b,c);struct nf_socket *inet=sv_netfd_get(&services,d->node);if(inet)return netfd_data(p,inet,b,c,op==42?VM_SOCK_RECV:VM_SOCK_SEND,0,0,0,0);if(c>4096)return -22;unsigned n=(unsigned)c;if(user_check(p,b,n,op==42))return -14;unsigned char tmp[SV_CAP];if(n>SV_CAP)n=SV_CAP;int r;if(op==42){r=sv_issocket(d->node)?pf_recv_rights(&posix_fds,&services,&fds[p],p,d->node,tmp,n,0,0,0,0,0,0):sv_stream_read(&services,d->node,tmp,n);if(r>0)user_copy(p,b,tmp,(unsigned)r,1);}else{user_copy(p,b,tmp,n,0);r=sv_stream_write(&services,d->node,tmp,n);}return r;
}
/* Only called while descriptor operations are serialized. User pages are
 * checked before any data is consumed from the socket. */
static int64_t socket_io(unsigned i,uint64_t fd,uint64_t request){
    unsigned p=sched.thread[i].proc;
    if(fd>=VF_FDS)return -9;
    struct vf_fd *d=vf_get(&fds[p],(unsigned)fd,0);
    if(!d)return -9;
    struct sl_pair *sock=sv_socket_get(&services,d->node);
    struct nf_socket *inet=sv_netfd_get(&services,d->node);
    if(!sock&&!inet)return -88;
    struct vm_socket_io req;
    if(user_check(p,request,sizeof(req),0))return -14;
    user_copy(p,request,&req,sizeof(req),0);
    if(req.direction>VM_SOCK_SEND||req.length>VM_SOCKET_IO_MAX)return -22;
    unsigned allowed=VM_MSG_DONTWAIT|(req.direction==VM_SOCK_RECV?VM_MSG_PEEK:VM_MSG_NOSIGNAL);
    if(req.flags&~allowed)return -95;
    if(inet)return netfd_data(p,inet,req.address,req.length,req.direction,req.flags,0,0,0);
    unsigned n=(unsigned)req.length;
    unsigned char tmp[SV_CAP]; /* bounded stack; short stream I/O is legal */
    if(n>sizeof(tmp))n=sizeof(tmp);
    if(n&&user_check(p,req.address,n,req.direction==VM_SOCK_RECV))return -14;
    unsigned side=sv_socket_side(d->node);
    int rc;
    if(req.direction==VM_SOCK_RECV){
        rc=pf_recv_rights(&posix_fds,&services,&fds[p],p,d->node,tmp,n,!!(req.flags&VM_MSG_PEEK),0,0,0,0,0);
        if(rc>0)user_copy(p,req.address,tmp,(unsigned)rc,1);
    }else{
        if(n)user_copy(p,req.address,tmp,n,0);
        rc=sl_write(sock,side,tmp,n);
    }
    return rc;
}
static int64_t socket_msg(unsigned i,uint64_t fd,uint64_t request){
    unsigned p=sched.thread[i].proc;
    if(fd>=VF_FDS)return -9;
    struct vf_fd *d=vf_get(&fds[p],(unsigned)fd,0);if(!d)return -9;
    struct nf_socket *inet=sv_netfd_get(&services,d->node);
    if(!sv_issocket(d->node)&&!inet)return -88;
    struct vm_socket_msg req;
    if(user_check(p,request,sizeof(req),0))return -14;
    user_copy(p,request,&req,sizeof(req),0);
    if(req.direction>VM_SOCK_SEND||req.length>VM_SOCKET_MSG_MAX||req.count>VM_SCM_FDS||req.result_flags)return -22;
    unsigned allowed=VM_MSG_DONTWAIT|(req.direction==VM_SOCK_RECV?VM_MSG_PEEK|VM_MSG_CMSG_CLOEXEC:VM_MSG_NOSIGNAL);
    if(req.flags&~allowed)return -95;
    if(inet){
        if(req.direction==VM_SOCK_SEND&&req.count)return -95;
        if(req.direction==VM_SOCK_RECV&&user_check(p,request,sizeof(req),1))return -14;
        int64_t rc=netfd_data(p,inet,req.address,req.length,req.direction,req.flags&~VM_MSG_CMSG_CLOEXEC,0,0,&req.result_flags);
        if(rc>=0&&req.direction==VM_SOCK_RECV){req.count=0;user_copy(p,request,&req,sizeof(req),1);}
        return rc;
    }
    unsigned n=(unsigned)req.length;
    unsigned char tmp[VM_SOCKET_MSG_MAX];
    if(n&&user_check(p,req.address,n,req.direction==VM_SOCK_RECV))return -14;
    if(req.direction==VM_SOCK_SEND){
        if(n)user_copy(p,req.address,tmp,n,0);
        return pf_send_rights(&posix_fds,&services,&fds[p],p,d->node,tmp,n,req.descriptors,req.count);
    }
    if(user_check(p,request,sizeof(req),1))return -14;
    int rc=pf_recv_rights(&posix_fds,&services,&fds[p],p,d->node,tmp,n,!!(req.flags&VM_MSG_PEEK),1,req.descriptors,&req.count,!!(req.flags&VM_MSG_CMSG_CLOEXEC),&req.result_flags);
    if(rc>0)user_copy(p,req.address,tmp,(unsigned)rc,1);
    if(rc>=0)user_copy(p,request,&req,sizeof(req),1);
    return rc;
}
/* Private file mappings have no dependence on a VFS node lifetime.
 * Make all frames resident but inaccessible during I/O; commit only if
 * the complete snapshot succeeds. Disk I/O is serialized by fs_worker. */
static int64_t file_map_private(unsigned p,uint64_t fd,uint64_t ptr){
    struct vf_fd *d=fd<VF_FDS?vf_get(&fds[p],(unsigned)fd,VF_READ):0;
    if(!d)return -9;
    struct vm_mem_map req;
    if(user_check(p,ptr,sizeof(req),0))return -14;user_copy(p,ptr,&req,sizeof(req),0);
    uint64_t size;unsigned node=d->node-1;struct sm_file *mem=sv_memory_get(&services,d->node);
    if(mem)size=mem->size;
    else{
        if(node>=VF_NODES||vfs.node[node].type!=VF_REG)return -19;
        size=vfs.node[node].size;
        if(!disk.inode[node]&&!vfs.node[node].data)return -19;
        if(disk.inode[node]&&txn.failed)return -5;
    }
    int rc=file_map_range(size,&req);if(rc)return rc;
    unsigned first,count=(unsigned)(req.length/VP_SIZE);
    if(count>vp_free_count(&pool))return -12;
    rc=vm_find_run(p,count,extended_task[p],&first);if(rc)return rc;
    unsigned reserved=0;
    /* Reserve the whole run first. Other threads may demand existing
       mappings while disk waits release the scheduler lock. */
    for(unsigned j=0;j<count;j++)arena[p][first+j].perm=VM_PROT_NONE;
    for(;reserved<count;reserved++){
        unsigned f=frame_new();if(!f){rc=-12;break;}
        arena[p][first+reserved].frame=f;
        uint64_t off=req.offset+(uint64_t)reserved*VP_SIZE;
        unsigned n=(unsigned)((size-off)>VP_SIZE?VP_SIZE:size-off);
        uint8_t *dst=vp_address(&pool,f);
        if(mem){int k=sm_io(mem,&pool,off,dst,n,0);rc=k==(int)n?0:k<0?k:-5;}
        else if(disk.inode[node])rc=storage_read(&disk,node,off,dst,n);
        else{memcpy(dst,vfs.node[node].data+off,n);rc=0;}
        if(rc)break;
    }
    if(rc){for(unsigned j=0;j<count;j++)unmap_slot(p,first+j);return rc;}
    for(unsigned j=0;j<count;j++){
        struct vp_slot *v=&arena[p][first+j];v->perm=(uint8_t)req.protection;
        replace_page(p,first+j,slot_desc(v));
    }
    return (int64_t)vp_va(first);
}
static int64_t memfd_map(unsigned p,uint64_t fd,uint64_t ptr){
    if(fd>=VF_FDS)return -9;
    struct vf_fd *d=vf_get(&fds[p],(unsigned)fd,VF_READ);if(!d)return -9;
    struct sm_file *mem=sv_memory_get(&services,d->node);if(!mem)return -19;
    struct vm_mem_map r;
    if(user_check(p,ptr,sizeof(r),0))return -14;user_copy(p,ptr,&r,sizeof(r),0);
    if(!r.length||r.length%VP_SIZE||r.offset%VP_SIZE||!vp_map_perm(r.protection)||r.length>(uint64_t)SM_PAGES*VP_SIZE)return -22;
    if((r.protection&VP_W)&&!(d->flags&VF_WRITE))return -13;
    unsigned need=(unsigned)(r.length/VP_SIZE),first;
    if(r.offset/VP_SIZE>=mem->pages||need>mem->pages-r.offset/VP_SIZE)return -22;
    unsigned start=(unsigned)(r.offset/VP_SIZE);
    int rc=vm_find_run(p,need,1,&first);if(rc)return rc;
    for(unsigned j=0;j<need;j++){unsigned frame=mem->frame[start+j];if(!frame||pool.refs[frame-1]>=VP_RESERVED-1)return -23;}
    for(unsigned j=0;j<need;j++){
        unsigned frame=mem->frame[start+j];if(vp_ref(&pool,frame))fail("memfd map preflight");
        arena[p][first+j]=(struct vp_slot){.frame=frame,.perm=(unsigned char)r.protection,.max_perm=(unsigned char)(VP_R|((d->flags&VF_WRITE)?VP_W:0)),.shared=1};
        replace_page(p,first+j,slot_desc(&arena[p][first+j]));
    }
    return (int64_t)vp_va(first);
}
static int socket_control(unsigned p,uint64_t fd,uint64_t arg,unsigned op){
    if(fd>=VF_FDS)return -9;
    struct vf_fd *d=vf_get(&fds[p],(unsigned)fd,0);
    if(!d)return -9;
    struct nf_socket *inet=sv_netfd_get(&services,d->node);
    if(inet){int rc=netfd_access(p);if(rc)return rc;
        if(op==VM_SYS_POSIX_SHUTDOWN)return arg<=2?nf_shutdown(inet,&network,(unsigned)arg):-22;
        return arg<=UINT32_MAX?nf_option(inet,&network,(unsigned)arg):-92;}
    struct sl_pair *sock=sv_socket_get(&services,d->node);
    if(!sock)return -88;
    if(op==VM_SYS_POSIX_SHUTDOWN){
        if(arg>VM_SHUT_RDWR)return -22;
        int rc=sl_shutdown(sock,sv_socket_side(d->node),(unsigned)arg);
        if(!rc&&(arg==VM_SHUT_RD||arg==VM_SHUT_RDWR))pf_anc_clear(&posix_fds,&services,d->node);
        return rc;
    }
    switch(arg){
    case VM_SOCK_TYPE:case VM_SOCK_DOMAIN:return 1; /* SOCK_STREAM, AF_UNIX */
    case VM_SOCK_ERROR:case VM_SOCK_PROTOCOL:return 0;
    case VM_SOCK_SNDBUF:case VM_SOCK_RCVBUF:return SL_CAP;
    default:return -92;
    }
}
static int netfd_new(unsigned p,unsigned type,uint64_t flags){
    if(flags&~(uint64_t)(VM_O_CLOEXEC|VM_O_NONBLOCK))return -22;
    services.net=&network;
    int fd=sv_netfd(&services,&fds[p],type);if(fd<0)return fd;
    struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)fd);if(!o)fail("netfd description");
    o->nonblock=!!(flags&VM_O_NONBLOCK);posix_fds.slots[p][fd].cloexec=!!(flags&VM_O_CLOEXEC);return fd;
}
static int64_t local_control(unsigned p,unsigned op,uint64_t a,uint64_t b,uint64_t c){
    if(op==VM_SYS_LOCAL_CREATE){
        if(a&~(uint64_t)(VM_O_CLOEXEC|VM_O_NONBLOCK))return -22;
        int fd=sv_local_new(&services,&fds[p]);if(fd<0)return fd;
        struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)fd);if(!o)fail("local description");
        o->nonblock=!!(a&VM_O_NONBLOCK);posix_fds.slots[p][fd].cloexec=!!(a&VM_O_CLOEXEC);return fd;
    }
    struct vf_fd *f=a<VF_FDS?vf_get(&fds[p],(unsigned)a,0):0;if(!f)return -9;
    struct sl_pair *q=sv_socket_get(&services,f->node);if(!q)return -88;
    unsigned side=sv_socket_side(f->node),id=(f->node-SV_SOCKET_BASE)/2;
    struct vm_local_addr addr={0};
    if(op==VM_SYS_LOCAL_BIND||op==VM_SYS_LOCAL_CONNECT){
        if(side)return -22;
        if(user_check(p,b,sizeof(addr),0))return -14;user_copy(p,b,&addr,sizeof(addr),0);
        return op==VM_SYS_LOCAL_BIND?sl_bind(services.sockets,id,&addr):sl_connect_cred(services.sockets,id,&addr,(struct vm_peercred){(int32_t)p+1,1000,1000});
    }
    if(op==VM_SYS_LOCAL_LISTEN){
        if(side||b>INT32_MAX)return -22;int r=sl_listen(q,(unsigned)b);
        if(!r)q->identity[0]=(struct vm_peercred){(int32_t)p+1,1000,1000};
        return r;
    }
    if(op==VM_SYS_LOCAL_PEERCRED){
        struct vm_peercred cred;int r=sl_peercred(q,side,&cred);if(r)return r;
        if(user_check(p,b,sizeof(cred),1))return -14;user_copy(p,b,&cred,sizeof(cred),1);return 0;
    }
    if(op==VM_SYS_LOCAL_NAME){
        if(c>1)return -22;if(c&&q->mode!=SL_CONNECTED)return -107;
        if(user_check(p,b,sizeof(addr),1))return -14;
        addr=q->address[side^(unsigned)c];user_copy(p,b,&addr,sizeof(addr),1);return 0;
    }
    if(op==VM_SYS_LOCAL_ACCEPT){
        if(c&~(uint64_t)(VM_O_CLOEXEC|VM_O_NONBLOCK))return -22;
        if(b&&user_check(p,b,sizeof(addr),1))return -14;
        int fd=sv_local_accept(&services,&fds[p],f->node,b?&addr:0);if(fd<0)return fd;
        struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)fd);if(!o)fail("local accept description");
        o->nonblock=!!(c&VM_O_NONBLOCK);posix_fds.slots[p][fd].cloexec=!!(c&VM_O_CLOEXEC);
        if(b)user_copy(p,b,&addr,sizeof(addr),1);return fd;
    }
    return -38;
}
static int64_t netfd_control(unsigned p,unsigned op,uint64_t a,uint64_t b,uint64_t c){
    int rc=netfd_access(p);if(rc)return rc;
    if(op==VM_SYS_NETFD_DNS){struct vm_dhcp_info info;vd_info(&network,ticks(),&info);return info.dns?info.dns:-101LL;}
    if(op==VM_SYS_NETFD_CREATE)return a<=UINT32_MAX?netfd_new(p,(unsigned)a,b):-22;
    struct vf_fd *d=a<VF_FDS?vf_get(&fds[p],(unsigned)a,0):0;if(!d)return -9;
    struct nf_socket *f=sv_netfd_get(&services,d->node);if(!f)return -88;
    struct vm_net_addr peer;
    switch(op){
    case VM_SYS_NETFD_BIND:case VM_SYS_NETFD_CONNECT:{
        if(user_check(p,b,sizeof(peer),0))return -14;user_copy(p,b,&peer,sizeof(peer),0);if(peer.reserved)return -22;
        if(op==VM_SYS_NETFD_BIND)return nf_bind(f,&network,peer);
        uint32_t seed[2]={0};
        if(f->type==1&&f->mode==NF_NEW){int z=net_random((unsigned char*)seed,sizeof(seed));if(z!=(int)sizeof(seed))return z<0?z:-11;}
        rc=nf_connect(f,&network,peer,seed[0],seed[1]);
        if(rc==-24)puts("[NET] TCP table full\n");
        return rc;
    }
    case VM_SYS_NETFD_LISTEN:return b<=INT32_MAX?nf_listen(f,&network):-22;
    case VM_SYS_NETFD_NAME:
        if(c>1||user_check(p,b,sizeof(peer),1))return c>1?-22:-14;
        rc=nf_getname(f,&network,(unsigned)c,&peer);if(!rc)user_copy(p,b,&peer,sizeof(peer),1);return rc;
    case VM_SYS_NETFD_ACCEPT:{
        if(b&&user_check(p,b,sizeof(peer),1))return -14;
        if(f->mode!=NF_LISTEN)return -22;
        int fd=netfd_new(p,1,c);if(fd<0)return fd;
        struct nf_socket *result=sv_netfd_get(&services,fds[p].fd[fd].node);
        rc=nf_accept(f,result,&network);
        if(rc){pf_close(&posix_fds,&services,&fds[p],p,(unsigned)fd);return rc;}
        if(b)user_copy(p,b,&result->peer,sizeof(peer),1);return fd;
    }
    case VM_SYS_NETFD_SETOPT:
        /* Native TCP immediately emits queued data; NODELAY=1 is its
         * inherent behavior. No fake buffering, keepalive, or reuse. */
        return f->type==1&&b==1&&c==1?0:-92;
    default:return -38;
    }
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
#ifdef VM_TARGET_PI
    txn.wall_seconds = (uint32_t)pi_wall_seconds();
#else
    txn.wall_seconds = rtc_ready ? bios_devices.rtc_seconds() : 0;
#endif
}

static int file_stat(unsigned proc, unsigned node, uint64_t dest) {
    if (user_check(proc, dest, sizeof(struct vm_stat), 1)) return -14;
    struct vm_stat info = { .inode = node + 1, .links = 1 };
    if (sv_ismemory(node + 1)) {struct sm_file *m=sv_memory_get(&services,node+1);info.mode=0100600;info.uid=1000;info.gid=1000;info.size=m->size;info.blocks=(uint64_t)m->pages*8;}
    else if (sv_isnotify(node+1)) {info.mode=0600;info.uid=1000;info.gid=1000;}
    else if (sv_issocket(node + 1)||sv_isnetfd(node+1)) {info.mode=0140600;info.uid=1000;info.gid=1000;}
    else if (sv_ispty(node + 1)) {info.mode=0020600;info.size=0;}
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

/* POSIX-created regular files are owned by the single guest account (1000).
 * Pre-existing root-owned fixtures keep native capability access; this is not
 * a multi-user credential model. Existing descriptors retain open rights. */
static int file_permission(unsigned node,unsigned flags){
    if(node>=VF_NODES||!disk.inode[node]||vfs.node[node].type!=VF_REG)return 0;
    if(txn.failed)return -5;
    struct ex_inode inode;int r=ex_inode_get(&disk.fs,disk.inode[node],&inode);if(r)return r;
    if(inode.uid==0)return 0; /* historical native root-owned data */
    unsigned bits=inode.mode>>(inode.uid==1000?6:inode.gid==1000?3:0);
    if(((flags&VF_READ)&&!(bits&4))||((flags&VF_WRITE)&&!(bits&2)))return -13;
    return 0;
}
static int file_open_raw(unsigned proc, const char *path, uint64_t flags) {
    if (flags > 7) return -22;
    int writable = persistent.enabled ? persistent.node : -1;
    if ((flags & VF_WRITE) && txn.enabled && !txn.failed && !md_protected(path)) {
        int node = vf_lookup(&vfs, path);
        if (node >= 0 && disk.inode[node] && vfs.node[node].type == VF_REG && !md_protected_inode(&disk,&vfs,(unsigned)node)) writable = node;
    }
    return vf_open_mode(&vfs, &fds[proc], path, (unsigned)flags, writable);
}

static int file_open(unsigned proc,const char *path,uint64_t flags){
    int node=vf_lookup(&vfs,path);if(node<0)return node;
    int r=file_permission((unsigned)node,(unsigned)flags);return r?r:file_open_raw(proc,path,flags);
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

/* Single serialized filesystem-worker operation. Creation and truncation
 * retain the existing journal, capability and protected-inode checks.
 * POSIX regular-file creation commits ownership and mode with the inode. */
static int file_open_compat(unsigned p,uint64_t address,uint64_t flags,uint64_t mode){
    unsigned rw=(unsigned)(flags&7u);
    if(flags&~UINT64_C(1023)||!(rw&3u)||((rw&VM_O_APPEND)&&!(rw&VM_O_WRITE))||
       ((flags&VM_O_EXCL)&&!(flags&VM_O_CREATE))||((flags&VM_O_TRUNC)&&!(rw&VM_O_WRITE))||
       ((flags&VM_O_CREATE)&&(flags&VM_O_DIRECTORY)))return -22;
    if((flags&VM_O_CREATE)&&(mode&~UINT64_C(0777)))return -95;
    if(((rw&VM_O_WRITE)||(flags&(VM_O_CREATE|VM_O_TRUNC)))&&!(proc_caps[p]&VM_CAP_DISK_WRITE))return -13;
    unsigned f=0;while(f<VF_FDS&&fds[p].fd[f].node)f++;if(f==VF_FDS)return -24;
    char path[VF_PATH];int follow=!(flags&VM_O_NOFOLLOW)&&!(flags&VM_O_EXCL);
    int rc=user_path_mode(p,address,path,follow,!!(flags&VM_O_CREATE));if(rc)return rc;
    int node=vf_lookup(&vfs,path);
    if(node>=0){
        if(txn.failed&&disk.inode[node])return -5;
        if((flags&VM_O_CREATE)&&(flags&VM_O_EXCL))return -17;
        if(vfs.node[node].type==VF_LNK)return -40;
        if((flags&VM_O_DIRECTORY)&&vfs.node[node].type!=VF_DIR)return -20;
        rc=file_permission((unsigned)node,rw);if(rc)return rc;
    }else{
        if(!(flags&VM_O_CREATE))return node;
        fs_clock_stamp();rc=md_operation_mode(&txn,&disk,&vfs,&persistent,MD_CREATE,path,0,0,0,(unsigned)mode&~proc_umask[p],1000);
        if(rc)return rc;
        node=vf_lookup(&vfs,path);if(node<0)return -5;
    }
    if(flags&VM_O_TRUNC){
        if(vfs.node[node].type!=VF_REG)return -22;
        if(!disk.inode[node]||md_protected_inode(&disk,&vfs,(unsigned)node)||!txn.enabled)return -30;
        fs_clock_stamp();rc=md_resize(&txn,&disk,&vfs,&persistent,(unsigned)node,0);if(rc)return rc;
    }
    rc=file_open_raw(p,path,rw);
    if(rc>=0&&(flags&(VM_O_CLOEXEC|VM_O_NONBLOCK))){struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)rc);if(!o)fail("open file description");o->nonblock=!!(flags&VM_O_NONBLOCK);posix_fds.slots[p][rc].cloexec=!!(flags&VM_O_CLOEXEC);}
    return rc;
}
static int64_t file_syscall_inner(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c){
    unsigned p=sched.thread[i].proc;struct vf_table *t=&fds[p];char path[VF_PATH];
    if (op == VM_SYS_OPEN_COMPAT) return file_open_compat(p,a,b,c);
    if(op==VM_SYS_CHMOD){
        if(!(proc_caps[p]&VM_CAP_DISK_WRITE))return -13;
        if(b>0777||c>1)return -22;
        int n;
        if(c){struct vf_fd *d=a<VF_FDS?vf_get(t,(unsigned)a,0):0;if(!d)return -9;if(d->node>VF_NODES)return -95;n=(int)d->node-1;}
        else{int rc=user_path(p,a,path);if(rc)return rc;n=vf_lookup(&vfs,path);if(n<0)return n;}
        fs_clock_stamp();return md_chmod(&txn,&disk,&vfs,&persistent,(unsigned)n,(unsigned)b);
    }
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
    if(op==VM_SYS_READDIR_STAT){
        if(a>=VF_FDS)return -9;
        struct vf_fd *fd=vf_get(t,(unsigned)a,VF_READ);if(!fd)return -9;
        if(fd->node>VF_NODES||vfs.node[fd->node-1].type!=VF_DIR)return -20;
        if(txn.failed&&disk.inode[fd->node-1])return -5;
        if(user_check(p,b,sizeof(struct vm_dirent),1))return -14;
        unsigned next;const char *name;int len=vf_next(&vfs,fd,&next,&name);if(!len)return 0;
        unsigned idx=next-1;unsigned kind=vfs.node[idx].type;
        struct vm_dirent entry={.inode=disk.inode[idx]?disk.inode[idx]:idx+1,.next=next,.name_len=(uint16_t)len,
            .type=kind==VF_DIR?4:kind==VF_REG?8:kind==VF_LNK?10:2};
        memcpy(entry.name,name,(unsigned)len+1);user_copy(p,b,&entry,sizeof(entry),1);fd->pos=next;return 1;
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
        if(op==58||op==59||op==56){if(idx<0)return idx;rc=file_permission((unsigned)idx,op==56?VF_READ:VF_WRITE);if(rc)return rc;}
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
        if(kind==MD_CREATE)rc=md_operation_mode(&txn,&disk,&vfs,&persistent,MD_CREATE,path,other,md_io,len,0644,1000);
        else if(kind==MD_MKDIR)rc=md_operation_mode(&txn,&disk,&vfs,&persistent,MD_MKDIR,path,other,md_io,len,0755,1000);
        else rc=md_operation(&txn,&disk,&vfs,&persistent,kind,path,other,md_io,len);
        if(!rc&&alias>=0){ /* surviving link: preserve open descriptor offsets */
            for(unsigned q=0;q<VM_PROCS;q++)for(unsigned f=0;f<VF_FDS;f++)
                if(fds[q].fd[f].node==(unsigned)idx+1)fds[q].fd[f].node=(unsigned)alias+1;
        }
        return rc;
    }
    if(a<VF_FDS&&((op>=41&&op<=45)||op==51)&&sv_ismemory(t->fd[a].node)){
        struct vf_fd *d=&t->fd[a];struct sm_file *m=sv_memory_get(&services,d->node);
        if(op==41){pf_close(&posix_fds,&services,t,p,(unsigned)a);return 0;}
        if(op==51)return 0;
        if(op==45)return -20;
        if(op==44){
            if(c>2)return -22;uint64_t base=c==0?0:c==1?d->pos:m->size;
            if(base>INT64_MAX||(int64_t)b<-(int64_t)base||(int64_t)b>INT64_MAX-(int64_t)base)return -22;
            d->pos=(uint64_t)((int64_t)base+(int64_t)b);return (int64_t)d->pos;
        }
        if(op!=42&&op!=43)return -38;
        if(!(d->flags&(op==42?VF_READ:VF_WRITE)))return -9;
        if(c>4096)return -22;unsigned n=(unsigned)c;uint8_t tmp[SV_CAP];if(n>sizeof(tmp))n=sizeof(tmp);
        if(n&&user_check(p,b,n,op==42))return -14;
        if(op==43&&n)user_copy(p,b,tmp,n,0);
        int rc=sm_io(m,&pool,d->pos,tmp,n,op==43);
        if(rc>0){if(op==42)user_copy(p,b,tmp,(unsigned)rc,1);d->pos+=(unsigned)rc;}
        return rc;
    }
    if(a<VF_FDS&&sv_isstream(t->fd[a].node)){
        if(op==41){pf_close(&posix_fds,&services,t,p,(unsigned)a);return 0;}
        if(op==42||op==43)return pipe_io(i,op,a,b,c);
        if(op==44)return -29;if(op==45)return -20;if(op==51)return -22;
    }
    if(txn.failed&&op>=42&&op<=45&&a<VF_FDS&&file_on_disk(t->fd[a].node))return -5;
    if(op==40||op==46){int r=user_path(p,a,path);if(r)return r;
        if(txn.failed){int n=vf_lookup(&vfs,path);if(n>=0&&disk.inode[n])return -5;}
        if(op==46)return spawn_file(i,path,UINT64_MAX,0,0,0,0);return file_open(p,path,b);}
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
    if (v->type == VF_REG) {
        if (op == 43) return file_write(p, d, b, n);
        n = vf_available(v, d, n);
        if (!n) return 0;
        if (disk.inode[d->node - 1]) {
            int result = storage_read(&disk, d->node - 1, d->pos, disk_io, n);
            if (result) return result;
            user_copy(p, b, disk_io, n, 1);
#ifdef VM_TARGET_PI
        } else if (boot_volume.node_cluster[d->node - 1]) {
            vm_unlock(&sched);
            int result = fat32_read(&boot_volume, d->node - 1, d->pos, disk_io, n);
            vm_lock(&sched);
            if (result) return result;
            user_copy(p, b, disk_io, n, 1);
#endif
        } else {
            user_copy(p, b, (void *)(v->data + d->pos), n, 1);
        }
        d->pos += n;
        return n;
    }
    if(v->type!=VF_CON)return -19;
    unsigned done = 0;
    for (; done < n; done++) {
        unsigned char ch;
        if (op == 42) {
            int input = console_input_byte();
            if (input < 0) break;
            ch = (unsigned char)input;
            user_copy(p, b + done, &ch, 1, 1);
        } else {
            user_copy(p, b + done, &ch, 1, 0);
            if (ch == '\n') putc('\r');
            putc((char)ch);
        }
    }
    return done?(int64_t)done:-11;
}
static int64_t file_syscall(unsigned i,uint64_t op,uint64_t a,uint64_t b,uint64_t c){
    unsigned p=sched.thread[i].proc;
    if(a<VF_FDS&&(op==41||op==42||op==43||op==44||op==45||op==VM_SYS_READDIR_STAT)){
        struct pf_ofd *o=pf_get(&posix_fds,&fds[p],p,(unsigned)a);
        if(o)pf_sync(o,&fds[p].fd[a]);
        int64_t r=file_syscall_inner(i,op,a,b,c);
        if(o){if(op==41&&!r)pf_forget(&posix_fds,p,(unsigned)a);else pf_commit(o,&fds[p].fd[a]);}
        return r;
    }
    return file_syscall_inner(i,op,a,b,c);
}
static int64_t posix_poll(unsigned i,uint64_t address,uint64_t count){
    unsigned p=sched.thread[i].proc;
    if(count>VM_POLL_MAX)return -22;if(!count)return 0;
    struct vm_pollfd list[VM_POLL_MAX];unsigned bytes=(unsigned)count*sizeof(list[0]);
    if(user_check(p,address,bytes,1))return -14;user_copy(p,address,list,bytes,0);
    unsigned ready=0;
    for(unsigned j=0;j<count;j++){
        struct vm_pollfd *item=&list[j];unsigned events=0;
        if(item->fd>=0){
            struct vf_fd *d=vf_get(&fds[p],(unsigned)item->fd,0);
            if(!d)events=VM_POLLNVAL;
            else if(sv_isnetfd(d->node)&&!(proc_caps[p]&VM_CAP_NETWORK))events=VM_POLLERR;
            else if(sv_isnotify(d->node))events=nd_poll(sv_notify_get(&services,d->node),notify_now());
            else if(sv_isstream(d->node))events=pf_stream_poll(&services,d);
            else if(sv_ismemory(d->node))events=VM_POLLIN|VM_POLLOUT;
            else if(vfs.node[d->node-1].type==VF_CON){
                if(d->flags&VF_READ){
                    struct vx_terminal *term=&terminals[vx[i].sid];
                    if(term->active?(term->ready||term->eof||(!(term->tty.lflag&2)&&term->n)):console_input_ready())events|=VM_POLLIN;
                }
                if(d->flags&VF_WRITE)events|=VM_POLLOUT;
            }else events=VM_POLLIN|VM_POLLOUT;
        }
        item->revents=(int16_t)(events&((unsigned)(uint16_t)item->events|VM_POLLERR|VM_POLLHUP|VM_POLLNVAL));
        ready+=!!item->revents;
    }
    user_copy(p,address,list,bytes,1);return ready;
}
static void finish_process_notice(unsigned thread) {
    unsigned proc=sched.thread[thread].proc;
        if (thread >= CHILD_FIRST && life[thread].kind == 1) {
            unsigned parent = life[thread].owner;
            sched.thread[parent].child_event = 1;
            unsigned term=sched.thread[thread].state==FAULT?vx_fault_sig(thread):sched.thread[thread].cancelled;
            vx_process_queue(sched.thread[parent].proc,17,proc+1,term?2:1,term?term:(unsigned)sched.thread[thread].status);
            if(vx[thread].sid==proc+1)terminals[proc+1].active=0;
            if(vx[parent].action[17].handler==1||(vx[parent].action[17].flags&2)){
                life[thread].owner=0;life[thread].orphan=1;adopted_tasks++;
            }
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
                if(life[i].die_with_parent&&vm_live[sched.thread[i].proc]){
                    thread_exit_group(i,128+VM_SIGKILL,VM_SIGKILL);cancel_slot(i,VM_SIGKILL);
                }
                life[i].owner = 0;
                life[i].orphan = 1;
                life[i].exception_port = 0;
                adopted_tasks++;
                if (sched.thread[i].state == DONE || sched.thread[i].state == FAULT)
                    sched.thread[0].child_event = 1;
            }
        }
}

static void finish_task(unsigned thread) {
    unsigned proc=sched.thread[thread].proc;
    drop_timer(thread);task_futex_remove(thread);
    if(!vm_live[proc])fail("task live count");
    if(phase!=2){
        if(thread>=TEST_THREADS)clear_stack(thread);
        if(!--vm_live[proc]){reap_arena(proc);release_extended(proc);}
        return;
    }
    unsigned leader=proc_leader(proc);
    if(leader==VM_THREADS)fail("missing process leader");
    if(sched.thread[thread].state==FAULT||sched.thread[thread].cancelled){
        unsigned sig=sched.thread[thread].state==FAULT?vx_fault_sig(thread):sched.thread[thread].cancelled;
        thread_exit_group(thread,128+sig,sig);
    }
    thread_clear_tid(thread);
    if(is_posix_worker(thread)){
        if(sched.proc[proc].threads<2)fail("pthread count");
        sched.proc[proc].threads--;posix_tid[thread]=0;
        life_close(&life[thread]);reset_slot(thread,0);
    }
    /* Leader's fixed stack remains mapped until the whole process ends.
     * Workers use separate mmap-backed stacks; musl owns join cleanup. */
    if(--vm_live[proc])return;
    if(group_exiting[proc]){
        if(sched.thread[leader].state!=FAULT||!group_signal[proc]){
            sched.thread[leader].state=DONE;
            sched.thread[leader].status=(int)group_status[proc];
            sched.thread[leader].cancelled=group_signal[proc];
        }
    }
    finish_process_notice(leader);
    clear_stack(leader);reap_arena(proc);release_extended(proc);
    vn_close_owner(&network,proc);display_release(proc);
    if(fs_active)fs_pending_close|=UINT64_C(1)<<proc;
    else{pf_close_all(&posix_fds,&services,&fds[proc],proc);sv_proc_close(&services,&fds[proc],proc);}
}

/* The parent requests termination by generation-tagged child handle.
 * Running children stop at the next trap. A filesystem worker keeps its
 * target alive until the transaction returns and all DMA buffers are safe. */
static void cancel_slot(unsigned thread, unsigned signal) {
    struct vm_slot *slot = &sched.thread[thread];
    if (slot->state == DONE || slot->state == FAULT || slot->cancelled) return;
    slot->cancelled = signal;
    if (slot->state == FUTEX_WAIT) task_futex_remove(thread);
    slot->suspended = 0;
    if (slot->state == RUNNING) ipi(1u << slot->owner);
    else if (slot->state != READY && slot->state != IO_WAIT) enqueue(thread);
#ifdef VM_IO_CANCEL_TEST
    if (cancel_test_thread == (int)thread && fs_current_thread == (int)thread) {
        vb_resume();



    }
#endif
}

static int cancel_child(unsigned parent, uint64_t handle, unsigned signal) {
    if (signal != VM_SIGKILL && signal != VM_SIGINT && signal != VM_SIGTERM) return -22;
    int thread = life_decode(life, CHILD_FIRST, VM_THREADS, handle, parent, 1);
    if (thread < 0 || !vm_live[sched.thread[thread].proc]) return -3;
    if (sched.thread[thread].state == DONE || sched.thread[thread].state == FAULT)
        thread_exit_group((unsigned)thread,128+signal,signal);
    else cancel_slot((unsigned)thread, signal);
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
        if(vm_live[sched.thread[i].proc]&&(sched.thread[i].state==DONE||sched.thread[i].state==FAULT))
            thread_exit_group(i,128+VM_SIGKILL,VM_SIGKILL);
        else cancel_slot(i, VM_SIGKILL);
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
    return fs_current_thread == child && vb_deferred();
}
#endif

static int clock_read(unsigned proc, uint64_t clock, uint64_t dest) {
    struct vm_time value = {0};
    if (clock == VM_CLOCK_MONOTONIC)
        value = vm_time_from_ticks(now() - epoch, (uint32_t)frequency, 0);
    else if (clock == VM_CLOCK_REALTIME) {
#ifdef VM_TARGET_PI
        if (!pi_wall_seed) return -19;
        value.seconds=pi_wall_seconds(); /* approximate image/EXT4-seeded software clock */
#else
        if (!rtc_ready) return -19;
        value.seconds = bios_devices.rtc_seconds();
#endif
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
#ifdef VM_TARGET_PI
enum { PI_CFG_IDLE, PI_CFG_QUEUED, PI_CFG_DONE };
static unsigned pi_cfg_state, pi_cfg_width, pi_cfg_height, pi_cfg_fps;
static int pi_cfg_result;
static void pi_display_config_service(void) {
    if (__atomic_load_n(&pi_cfg_state, __ATOMIC_ACQUIRE) != PI_CFG_QUEUED) return;
    pi_cfg_result = vb_pi_display.configure(pi_cfg_width, pi_cfg_height, pi_cfg_fps);
    __atomic_store_n(&pi_cfg_state, PI_CFG_DONE, __ATOMIC_RELEASE);
}
static int64_t display_configure_pi(unsigned proc, uint64_t width, uint64_t height,
                                    uint64_t fps) {
    if (!(proc_caps[proc] & VM_CAP_DISPLAY)) return -13;
    if (display_owner != proc + 1) return -13;
    unsigned state = __atomic_load_n(&pi_cfg_state, __ATOMIC_ACQUIRE);
    if (state == PI_CFG_DONE) {
        int result = pi_cfg_result;
        __atomic_store_n(&pi_cfg_state, PI_CFG_IDLE, __ATOMIC_RELEASE);
        return result;
    }
    if (state == PI_CFG_QUEUED) return -11;
    if (__atomic_load_n(&pi_flip, __ATOMIC_ACQUIRE) != PI_FLIP_IDLE) return -11;
    if ((width == 0) != (height == 0)) return -22;
    if (width > UINT32_MAX || height > UINT32_MAX || fps > 240) return -22;
    pi_cfg_width = (unsigned)width;
    pi_cfg_height = (unsigned)height;
    pi_cfg_fps = (unsigned)fps;
    pi_cfg_result = 0;
    __atomic_store_n(&pi_cfg_state, PI_CFG_QUEUED, __ATOMIC_RELEASE);
    ipi(1);
    return -11;
}
static void pi_flip_service(void) {
    if (__atomic_load_n(&pi_flip, __ATOMIC_ACQUIRE) != PI_FLIP_QUEUED) return;
    int result = vb_pi_display.present(framebuffer);
    vm_lock(&sched);
    pi_flip_result = result;
    if(!result && !pi_first_frame){
        pi_first_frame=1;puts("[PI] First desktop frame presented\n");
    }
    __atomic_store_n(&pi_flip, display_owner ? PI_FLIP_COMPLETE : PI_FLIP_IDLE, __ATOMIC_RELEASE);
    vm_unlock(&sched);
}
#endif

static int64_t display_syscall(unsigned p, unsigned op, uint64_t a) {
    if (!(proc_caps[p] & VM_CAP_DISPLAY)) return -13;
#ifdef VM_TARGET_PI
    enum pi_flip_state state = __atomic_load_n(&pi_flip, __ATOMIC_ACQUIRE);
    if (op == VM_SYS_DISPLAY_PRESENT && display_owner == p + 1 && state == PI_FLIP_COMPLETE) {
        __atomic_store_n(&pi_flip, PI_FLIP_IDLE, __ATOMIC_RELEASE);
        return pi_flip_result;
    }
    struct vm_display_info info;
    if (op != VM_SYS_DISPLAY_CLOSE && vb_pi_display.info(&info)) return -19;
    int in_flight = state != PI_FLIP_IDLE;
#else
    display_poll();
    struct vb_frame graphics;
    if(vb_display.status(&graphics))return -19;
    struct vm_display_info info = {graphics.width, graphics.height, graphics.width * 4, VM_PIX_XRGB8888};
    int in_flight = graphics.busy;
#endif
    if (op == VM_SYS_DISPLAY_OPEN) {
        if (user_check(p, a, sizeof(info), 1)) return -14;
        if (display_owner && display_owner != p + 1) return -16;
        if (!display_owner) {
            if (in_flight) return -11;
#ifndef VM_TARGET_PI
            vb_display.reset();


#endif
            memset(framebuffer, 0, (size_t)info.width * info.height * 4);
#ifdef VM_TARGET_PI
            vb_pi_display.damage(0,0,info.width,info.height);
#endif
            input_clear();
            display_owner = p + 1;
        }
        user_copy(p, a, &info, sizeof(info), 1);
        return 0;
    }
    if (display_owner != p + 1) return -13;
    if (op == VM_SYS_DISPLAY_CLOSE) {
#ifndef VM_TARGET_PI
        puts("[GPU] partial present frames="); dec((unsigned)graphics.transfer_frames);
        puts(" transferred KiB="); dec((unsigned)(graphics.transfer_bytes / 1024)); puts("\n");
#endif
        display_release(p);
        return 0;
    }
    if (op == VM_SYS_DISPLAY_PRESENT) {
#ifdef VM_TARGET_PI
        if (!in_flight) {
            __atomic_store_n(&pi_flip, PI_FLIP_QUEUED, __ATOMIC_RELEASE);
            ipi(1);
        }
        return -11;
#else
        return vb_display.present();
#endif
    }
    if (op == VM_SYS_INPUT_INFO) {
        if (user_check(p, a, sizeof(struct vm_input_info), 1)) return -14;
#ifdef VM_TARGET_PI
        struct vm_input_info input;
        vb_pi_input.info(&input);
#else
        struct vm_input_info input;
        vb_input.info(&input);

#endif
        user_copy(p, a, &input, sizeof(input), 1);
        return 0;
    }
    if (op == VM_SYS_INPUT_READ) {
        if (user_check(p, a, sizeof(struct vm_input_event), 1)) return -14;
        struct vm_input_event event;
        int result = input_get(&event);
        if (!result) user_copy(p, a, &event, sizeof(event), 1);
        return result;
    }
    if (op == VM_SYS_DISPLAY_BLIT) {
#ifndef VM_TARGET_PI
        if (graphics.present_ack) return -11;
#endif
        if (in_flight) return -11;
        struct vm_display_blit rect;
        if (user_check(p, a, sizeof(rect), 0)) return -14;
        user_copy(p, a, &rect, sizeof(rect), 0);
        if (!display_blit_fits(&rect, info.width, info.height) ||
            (uint64_t)rect.width * rect.height * 4 > 65536) return -22;
        for (unsigned y = 0; y < rect.height; y++)
            if (user_check(p, rect.pixels + (uint64_t)y * rect.stride, rect.width * 4, 0)) return -14;
        for (unsigned y = 0; y < rect.height; y++)
            user_copy(p, rect.pixels + (uint64_t)y * rect.stride,
                      &framebuffer[(rect.y + y) * info.width + rect.x], rect.width * 4, 0);
#ifndef VM_TARGET_PI
        vb_display.damage(rect.x,rect.y,rect.width,rect.height);
#else
        vb_pi_display.damage(rect.x,rect.y,rect.width,rect.height);
#endif
        return 0;
    }
    return -38;
}

static int64_t clipboard_syscall(unsigned proc, unsigned operation, uint64_t address, uint64_t limit) {
    if (!(proc_caps[proc] & VM_CAP_DISPLAY)) return -13;
    if (limit > VM_CLIPBOARD_MAX) return -22;
    if (operation == VM_SYS_CLIPBOARD_SET) {
        int result = user_check(proc, address, (unsigned)limit, 0);
        if (result) return result;
        user_copy(proc, address, clipboard, (unsigned)limit, 0);
        if (limit < clipboard_length)
            memset(clipboard + limit, 0, clipboard_length - (unsigned)limit);
        clipboard_length = (unsigned)limit;
    } else if (limit) {
        if (limit < clipboard_length) return -34;
        int result = user_check(proc, address, clipboard_length, 1);
        if (result) return result;
        user_copy(proc, address, clipboard, clipboard_length, 1);
    }
    return clipboard_length;
}

#ifdef VM_TARGET_PI

/* Radio initialization is CPU0-only, with no scheduler lock held. */
static int pi_wifi_start(void){
    if(vb_pi_net.available())return 0;
    pi_wifi_requested=0;puts("[PI-WIFI] SDIO init (built-in firmware set)\n");
    uint8_t board_mac[6];if(!vb_pi_display.board_mac(board_mac))vb_pi_net.set_board_mac(board_mac);
    pi_wifi_busy=1;int rc=vb_pi_net.init();pi_wifi_busy=0;
    if(rc)vm_pi_log("[PI-WIFI] Bring-up unavailable (%d)\n",rc);
    else puts("[PI-WIFI] Ready; use wifi scan\n");
    return rc;
}

static int wifi_syscall(unsigned proc, unsigned operation, uint64_t address) {
    if (!(proc_caps[proc] & VM_CAP_NETWORK)) return -13;
    if(operation==VM_SYS_WIFI_INIT){
        vm_unlock(&sched);int rc=pi_wifi_start();vm_lock(&sched);return rc;
    }
    if (operation != VM_SYS_WIFI_STATUS && !vb_pi_net.available()) return -19;
    union {
        struct vm_wifi_join join;
        struct vm_wifi_status status;
        struct vm_wifi_scan scan;
    } request = {0};
    unsigned size = 0;
    if (operation == VM_SYS_WIFI_JOIN) {
        if (user_check(proc, address, sizeof(request.join), 0)) return -14;
        user_copy(proc, address, &request.join, sizeof(request.join), 0);
        if (fdt_strlen((const unsigned char *)request.join.ssid, sizeof(request.join.ssid)) ==
            sizeof(request.join.ssid) ||
            fdt_strlen((const unsigned char *)request.join.passphrase, sizeof(request.join.passphrase)) ==
            sizeof(request.join.passphrase)) return -22;
    } else if (operation != VM_SYS_WIFI_LEAVE) {
        size = operation == VM_SYS_WIFI_SCAN ? sizeof(request.scan) : sizeof(request.status);
        if (user_check(proc, address, size, 1)) return -14;
    }

    /* The deferred CPU0 caller keeps sole ownership of the radio state. */
    vm_unlock(&sched);
    pi_wifi_busy = 1;
    int result;
    switch (operation) {
    case VM_SYS_WIFI_STATUS:
        result = vb_pi_net.status(&request.status);
        break;
    case VM_SYS_WIFI_SCAN:
        result = vb_pi_net.scan(request.scan.aps, VM_WIFI_SCAN_MAX);
        if (result >= 0) request.scan.count = (unsigned)result;
        break;
    case VM_SYS_WIFI_JOIN:
        result = vb_pi_net.connect(request.join.ssid, request.join.passphrase);
        for (size_t i = 0; i < sizeof(request.join); i++) ((volatile uint8_t *)&request.join)[i] = 0;
        break;
    default:
        result = vb_pi_net.disconnect();
        break;
    }
    pi_wifi_busy = 0;
    vm_lock(&sched);
    if(operation==VM_SYS_WIFI_LEAVE || operation==VM_SYS_WIFI_JOIN) {
        if(network.send)pi_net_link(&network,&pi_net_tx,0);
    }
    if(operation==VM_SYS_WIFI_STATUS && request.status.state==VM_WIFI_ASSOCIATED)request.status.address=network.info.address;
    if (result < 0) return -5;
    if (size) user_copy(proc, address, &request, size, 1);
    return 0;
}
#endif

#include "abi/power_calls.h"
/* Executed only by the CPU0 filesystem worker. Fence new writes before reset.
 * This is a confirmed system-wide operation, not a per-process exit. */
static long power_control(unsigned proc,uint64_t mode,uint64_t confirm){
    if(confirm!=VM_POWER_CONFIRM||(mode!=VM_POWER_OFF&&mode!=VM_POWER_REBOOT))return -22;
    if(!(proc_caps[proc]&VM_CAP_MOUNT)||!(proc_caps[proc]&VM_CAP_DISK_WRITE))return -13;
    if(!fs_active)return -16;
    if(disk.mounted){
        if(txn.failed||persistent.failed||disk.cache.write_failed)return -5;
        int rc=fs_mount_control(VM_DISK_READ_ONLY);if(rc)return rc;
        if((rc=tx_flush(&disk)))return md_fence(&txn,&persistent,rc);
    }
    puts(mode==VM_POWER_REBOOT?"[POWER] reboot: storage fenced and flushed\n":"[POWER] off: storage fenced and flushed\n");
    __atomic_store_n(&stop,1,__ATOMIC_RELEASE);
#ifdef VM_TARGET_PI
    vb_pi_audio.shutdown();
#endif
    bios.power(mode==VM_POWER_REBOOT);
    park();return -5;
}
#ifdef VM_TARGET_PI
/* Sole radio owner is CPU0. No SDIO I/O while holding the SMP scheduler lock.
 * vn_receive and queue manipulation are synchronized with socket syscalls. */
static void pi_radio_service(void){
    if(!vb_pi_net.available())return;
    static uint32_t last;
    uint32_t t=hal_get_time_us();if(t-last<2000)return;last=t;
    vb_pi_net.service();
    int linked=vb_pi_net.link_state()==VM_WIFI_ASSOCIATED;
    vm_lock(&sched);
    if(linked&&!network.send){uint8_t mac[6];vb_pi_net.get_mac(mac);if(vn_mac_valid(mac)){
        pi_net_link(&network,&pi_net_tx,mac);pi_dhcp_retry=0;puts("[PI-NET] WLAN linked; starting DHCP\n");
    }}else if(!linked&&network.send){pi_net_link(&network,&pi_net_tx,0);puts("[PI-NET] WLAN link lost\n");}
    if(!network.send){vm_unlock(&sched);return;}
    uint64_t tick=ticks();
    if(!network.info.address&&!vd_pending(&network)&&tick>=pi_dhcp_retry){
        uint32_t seed;
        if(net_random((unsigned char*)&seed,sizeof(seed))==(int)sizeof(seed)&&!vd_start(&network,seed,tick))
            pi_dhcp_retry=tick+1500;
    }
    unsigned char frame[VN_FRAME];
    for(unsigned i=0;i<8;i++){int n=vb_pi_net.receive(frame,sizeof(frame));if(n<=0)break;vn_receive(&network,frame,(unsigned)n);}
    vd_poll(&network,tick);vt_poll(&network,tick);
    unsigned n=pi_net_peek(&pi_net_tx,frame);
    vm_unlock(&sched);
    if(n){int r=vb_pi_net.send(frame,n);if(r!=-11){vm_lock(&sched);pi_net_pop(&pi_net_tx);if(r)network.dropped++;vm_unlock(&sched);}}
}
#endif
static void tcp_seed_pool(void){if(network.iss_count>=4)return;unsigned listeners=0;for(unsigned j=0;j<VN_TCP_LISTENERS;j++)listeners+=network.listeners[j].owner!=0;if(!listeners)return;uint32_t v;int r=net_random((unsigned char*)&v,sizeof(v));if(r==(int)sizeof(v))network.iss_pool[network.iss_count++]=v;}

static enum vm_state user_svc(unsigned i,uint64_t tick){
    struct vm_slot *s=&sched.thread[i];uint64_t *x=threads[i].ctx.c.x,a=x[0];
    switch(x[8]){
        case VM_SYS_THREAD_GETTID:x[0]=thread_tid(i);break;
        case VM_SYS_UMASK:x[0]=proc_umask[s->proc];proc_umask[s->proc]=(unsigned)a&0777;break;
        case VM_SYS_THREAD_SIGNAL:x[0]=(uint64_t)(int64_t)thread_signal(i,a,x[1],x[2]);break;
        case VM_SYS_THREAD_YIELD:x[0]=0;break;
        case VM_SYS_THREAD_EXIT_GROUP:thread_exit_group(i,(unsigned)a,0);s->status=(int)(a&255);return DONE;
        case VM_SYS_THREAD_EXIT:{
            if(x[2]){
                unsigned first,count;
                if(!is_posix_worker(i)||vp_range(x[1],x[2],&first,&count)){x[0]=(uint64_t)-22;break;}
                unsigned bad=0;for(unsigned j=first;j<first+count;j++)if(!arena[s->proc][j].perm)bad=1;
                if(bad){x[0]=(uint64_t)-22;break;}
                thread_clear_tid(i);if(map_change(s->proc,x[1],x[2],0,1))fail("thread unmap preflight");
            }
            s->status=(int)(a&255);return DONE;
        }
        case VM_SYS_MAP_ANY:{
            uint64_t len=a,prot=x[1];x[0]=(uint64_t)-22;
            if(len&&len<=VP_NORMAL_SLOTS*VP_SIZE&&!(len&(VP_SIZE-1))&&vp_map_perm(prot)){
                unsigned first;x[0]=(uint64_t)-12;
                if(!vm_find_run(s->proc,(unsigned)(len/VP_SIZE),extended_task[s->proc],&first)){
                    uint64_t addr=vp_va(first);if(!map_anon(s->proc,addr,len,prot))x[0]=addr;
                }else{
                    unsigned free=0,run=0,largest=0;
                    for(unsigned j=VP_LEGACY_SLOTS;j<VP_NORMAL_SLOTS;j++){
                        if(!arena[s->proc][j].perm){
                            free++;
                            if(++run>largest)largest=run;
                        }else run=0;
                    }
                    puts("[VM-DIAG] request_bytes=");
                    hex(len);
                    puts(" virtual_free_KiB=");
                    dec(free*4);
                    puts(" largest_block_KiB=");
                    dec(largest*4);
                    puts(" physical_free_KiB=");
                    dec(vp_free_count(&pool)*4);
                    puts("\n");
                }
            }break;
        }
        case VM_SYS_MAP_ANON:case VM_SYS_UNMAP:case VM_SYS_PROTECT:
            x[0]=(uint64_t)(int64_t)(x[8]==VM_SYS_MAP_ANON?map_anon(s->proc,a,x[1],x[2]):map_change(s->proc,a,x[1],x[2],x[8]==VM_SYS_UNMAP));break;
        case VM_SYS_POSIX_FORK:x[0]=(uint64_t)posix_fork(i);break;
        case VM_SYS_POSIX_EXEC:x[0]=(uint64_t)posix_exec(i,a,x[1]);break;
        case VM_SYS_POSIX_WAIT:{int64_t r=posix_wait(i,(int64_t)a,x[1],x[2]);if(r==-11)return JOIN_WAIT;x[0]=(uint64_t)r;break;}
        case VM_SYS_POSIX_GETPPID:{unsigned leader=proc_leader(s->proc);x[0]=leader&&leader<VM_THREADS?sched.thread[life[leader].owner].proc+1u:0;break;}
        case VM_SYS_POSIX_KILL:x[0]=(uint64_t)vx_send(i,(int64_t)a,x[1],x[2]);break;
        case VM_SIGPOLL:case VM_SIGACT:case VM_SIGMASK:case VM_SIGPENDING:case VM_SIGSTACK:case VM_SIGSUSPEND:case VM_SIGWAIT:
        case VM_GROUP:case VM_TTYGROUP:case VM_ITIMER:case VM_CONSOLE_ATTR:case VM_CONSOLE_READ:{
            int rc=vx_unix(i,(unsigned)x[8],a,x[1],x[2]);if(rc==-4096)return SIGNAL_WAIT;x[0]=(uint64_t)rc;break;}
        case VM_SYS_POSIX_DUP:{
            int rc=-9;if(a<VF_FDS&&x[1]<VF_FDS&&x[2]<=1)rc=pf_dup(&posix_fds,&services,&fds[s->proc],&fds[s->proc],s->proc,s->proc,(unsigned)a,(unsigned)x[1],(unsigned)x[2]);
            x[0]=(uint64_t)rc;break;}
        case VM_SYS_POSIX_FCNTL:x[0]=(uint64_t)(a<VF_FDS?pf_fcntl(&posix_fds,&services,&fds[s->proc],s->proc,(unsigned)a,x[1],x[2]):-9);break;
        case VM_SYS_POSIX_POLL:x[0]=(uint64_t)posix_poll(i,a,x[1]);break;
        case VM_SYS_DESKTOP_AUTO:x[0]=desktop_auto;break;
        case VM_SYS_WAIT_NOHANG:x[0]=(uint64_t)collect_child(i,a,1);break;
        case VM_SYS_POWER:x[0]=(uint64_t)power_control(s->proc,a,x[1]);break;
        case VM_SYS_AUDIO_STATUS:
#ifdef VM_TARGET_PI
            x[0]=(uint64_t)(int64_t)vb_pi_audio.status();
#else
            x[0]=(uint64_t)(int64_t)vb_audio.status();
#endif
            break;
        case VM_SYS_AUDIO_WRITE:{
            if(display_owner!=s->proc+1||!(proc_caps[s->proc]&VM_CAP_DISPLAY)){x[0]=(uint64_t)-13;break;}
            if(x[1]!=VM_AUDIO_BYTES){x[0]=(uint64_t)-22;break;}if(user_check(s->proc,a,VM_AUDIO_BYTES,0)){x[0]=(uint64_t)-14;break;}
            int16_t pcm[VM_AUDIO_FRAMES*2];user_copy(s->proc,a,pcm,sizeof(pcm),0);
#ifdef VM_TARGET_PI
            x[0]=(uint64_t)(int64_t)vb_pi_audio.submit(pcm);
#else
            x[0]=(uint64_t)(int64_t)vb_audio.submit(pcm,sizeof pcm);
#endif
            break;}
        case VM_SYS_CLIPBOARD_SET: case VM_SYS_CLIPBOARD_GET:
            x[0] = (uint64_t)clipboard_syscall(s->proc, (unsigned)x[8], a, x[1]);
            break;
#ifdef VM_TARGET_PI
        case VM_SYS_GPU_COLOR:{
            uint32_t color;int r=display_owner==s->proc+1?vb_pi_display.gpu_color(&color):-13;
            if(!r){if(user_check(s->proc,a,4,1))r=-14;else user_copy(s->proc,a,&color,4,1);}
            x[0]=(uint64_t)(int64_t)r;break;}
        case VM_SYS_WIFI_INIT: case VM_SYS_WIFI_STATUS: case VM_SYS_WIFI_SCAN: case VM_SYS_WIFI_JOIN: case VM_SYS_WIFI_LEAVE:
            x[0] = (uint64_t)wifi_syscall(s->proc, (unsigned)x[8], a);
            break;
#endif
        case 0: thread_exit_group(i,(unsigned)a,0);s->status=(int)(a&255);return DONE;
        case 2:x[0]=s->proc+1;break;
        case 6:if(!a||a>6000)x[0]=(uint64_t)-22;else{s->deadline=tick+a;return SLEEP;}break;
        case 32:{int64_t rc=collect_child(i,a,1);if(rc==-11){life[i].waiting=a;s->wait_port=1;return JOIN_WAIT;}x[0]=(uint64_t)rc;break;}
        case 60:{unsigned f[2];if(user_check(s->proc,a,sizeof(f),1)){x[0]=(uint64_t)-14;break;}int r=sv_pipe_new(&services,&fds[s->proc],f);if(!r)user_copy(s->proc,a,f,sizeof(f),1);x[0]=(uint64_t)r;break;}
        case VM_SYS_POSIX_SOCKETPAIR:case VM_SYS_POSIX_PIPE2:{unsigned f[2];if(x[1]&~(uint64_t)(VM_O_CLOEXEC|VM_O_NONBLOCK)){x[0]=(uint64_t)-22;break;}if(user_check(s->proc,a,sizeof(f),1)){x[0]=(uint64_t)-14;break;}int r=x[8]==VM_SYS_POSIX_SOCKETPAIR?sv_socketpair(&services,&fds[s->proc],f):sv_pipe_new(&services,&fds[s->proc],f);if(!r){if(x[8]==VM_SYS_POSIX_SOCKETPAIR){struct sl_pair *sock=sv_socket_get(&services,fds[s->proc].fd[f[0]].node);sock->identity[0]=sock->identity[1]=(struct vm_peercred){(int32_t)s->proc+1,1000,1000};}for(unsigned j=0;j<2;j++){struct pf_ofd *o=pf_get(&posix_fds,&fds[s->proc],s->proc,f[j]);if(!o)fail("pipe description");o->nonblock=!!(x[1]&VM_O_NONBLOCK);posix_fds.slots[s->proc][f[j]].cloexec=!!(x[1]&VM_O_CLOEXEC);}user_copy(s->proc,a,f,sizeof(f),1);}x[0]=(uint64_t)r;break;}
        case VM_SYS_LOCAL_PEERCRED:case VM_SYS_LOCAL_CREATE:case VM_SYS_LOCAL_BIND:case VM_SYS_LOCAL_LISTEN:
        case VM_SYS_LOCAL_CONNECT:case VM_SYS_LOCAL_ACCEPT:case VM_SYS_LOCAL_NAME:
            x[0]=(uint64_t)local_control(s->proc,(unsigned)x[8],a,x[1],x[2]);break;
        case VM_SYS_EVENTFD:case VM_SYS_TIMERFD:case VM_SYS_TIMERFD_SET:case VM_SYS_TIMERFD_GET:
            x[0]=(uint64_t)notify_control(s->proc,(unsigned)x[8],a,x[1],x[2]);break;
        case VM_SYS_NETFD_CREATE:case VM_SYS_NETFD_CONNECT:case VM_SYS_NETFD_BIND:case VM_SYS_NETFD_LISTEN:case VM_SYS_NETFD_ACCEPT:case VM_SYS_NETFD_NAME:case VM_SYS_NETFD_DNS:case VM_SYS_NETFD_SETOPT:
            x[0]=(uint64_t)netfd_control(s->proc,(unsigned)x[8],a,x[1],x[2]);break;
        case VM_SYS_NETFD_IO:{
            int64_t rc=netfd_io(i,a,x[1]);
            if(rc==-11){
                struct vm_net_io req;user_copy(s->proc,x[1],&req,sizeof(req),0);
                struct pf_ofd *o=pf_get(&posix_fds,&fds[s->proc],s->proc,(unsigned)a);
                if(o&&!o->nonblock&&!(req.flags&VM_MSG_DONTWAIT)){services.pipe_waits++;return PIPE_WAIT;}
            }
            x[0]=(uint64_t)rc;break;
        }
        case VM_SYS_MEMFD_CREATE:{
            if(a>1){x[0]=(uint64_t)-22;break;}
            services.mem_pool=&pool;int fd=sv_memfd(&services,&fds[s->proc]);
            if(fd>=0){struct pf_ofd *o=pf_get(&posix_fds,&fds[s->proc],s->proc,(unsigned)fd);if(!o)fail("memfd description");posix_fds.slots[s->proc][fd].cloexec=(uint8_t)a;}
            x[0]=(uint64_t)(int64_t)fd;break;
        }
        case VM_SYS_POSIX_FTRUNCATE:{
            struct vf_fd *d=a<VF_FDS?vf_get(&fds[s->proc],(unsigned)a,VF_WRITE):0;
            int rc=-9;
            if(d){
                struct sm_file *m=sv_memory_get(&services,d->node);
                if(m)rc=sm_resize(m,&pool,x[1]);
                else if(d->node<=VF_NODES&&vfs.node[d->node-1].type==VF_REG&&disk.inode[d->node-1]){
                    if(!(proc_caps[s->proc]&VM_CAP_DISK_WRITE))rc=-13;
                    else {fs_clock_stamp();rc=md_resize(&txn,&disk,&vfs,&persistent,d->node-1,x[1]);}
                }else rc=-22;
            }
            x[0]=(uint64_t)(int64_t)rc;break;
        }
        case VM_SYS_MEMFD_MAP:x[0]=(uint64_t)memfd_map(s->proc,a,x[1]);break;
        case VM_SYS_FILE_MAP_PRIVATE:x[0]=(uint64_t)file_map_private(s->proc,a,x[1]);break;
        case VM_SYS_POSIX_SOCKMSG:{
            int64_t rc=socket_msg(i,a,x[1]);
            if(rc==-11){
                struct vm_socket_msg req;user_copy(s->proc,x[1],&req,sizeof(req),0);
                struct pf_ofd *o=pf_get(&posix_fds,&fds[s->proc],s->proc,(unsigned)a);
                if(o&&!o->nonblock&&!(req.flags&VM_MSG_DONTWAIT)){services.pipe_waits++;return PIPE_WAIT;}
            }
            x[0]=(uint64_t)rc;break;
        }
        case VM_SYS_POSIX_SHUTDOWN:case VM_SYS_POSIX_SOCKOPT:
            x[0]=(uint64_t)(int64_t)socket_control(s->proc,a,x[1],(unsigned)x[8]);break;
        case VM_SYS_POSIX_SOCKIO:{
            int64_t rc=socket_io(i,a,x[1]);
            if(rc==-11){
                struct vm_socket_io req;
                user_copy(s->proc,x[1],&req,sizeof(req),0);
                struct pf_ofd *o=pf_get(&posix_fds,&fds[s->proc],s->proc,(unsigned)a);
                if(o&&!o->nonblock&&!(req.flags&VM_MSG_DONTWAIT)){services.pipe_waits++;return PIPE_WAIT;}
            }
            x[0]=(uint64_t)rc;break;
        }
        case 61:case VM_SYS_SPAWN_PTY:{char path[VF_PATH];int r=user_path(s->proc,a,path);x[0]=(uint64_t)(r?r:spawn_file(i,path,x[1],x[8]==VM_SYS_SPAWN_PTY?0:x[2],x[8]==VM_SYS_SPAWN_PTY,0,0));break;}
        case VM_SYS_SPAWN_EXPLICIT:x[0]=(uint64_t)spawn_explicit(i,a,x[1],x[2]);break;
        case VM_SYS_SPAWN_ARGS:{char path[VF_PATH];int r=user_path(s->proc,a,path);x[0]=(uint64_t)(r?r:spawn_file(i,path,x[2],0,x[2]!=UINT64_MAX,x[1],0));break;}
        case VM_SYS_GETRANDOM:{
            if(!(proc_caps[s->proc]&VM_CAP_ENTROPY)){x[0]=(uint64_t)-13;break;}
            if(x[1]>VRNG_BUFFER){x[0]=(uint64_t)-22;break;}
            if(user_check(s->proc,a,(unsigned)x[1],1)){x[0]=(uint64_t)-14;break;}
            unsigned char random[VRNG_BUFFER];
#ifdef VM_TARGET_PI
            int r=vb_pi_entropy.read(random,(unsigned)x[1]);
#else
            int r=vrng_nonblock(&entropy,random,(unsigned)x[1]);
#endif
            if(r>0)user_copy(s->proc,a,random,(unsigned)r,1);memset(random,0,sizeof(random));x[0]=(uint64_t)(int64_t)r;break;
        }
        case VM_SYS_SHARE_CHILD:x[0]=(uint64_t)(int64_t)share_child(i,a,x[1]);break;
        case VM_SYS_DISPLAY_OPEN:case VM_SYS_DISPLAY_BLIT:case VM_SYS_DISPLAY_PRESENT:case VM_SYS_DISPLAY_CLOSE:case VM_SYS_INPUT_READ:case VM_SYS_INPUT_INFO:x[0]=(uint64_t)display_syscall(s->proc,(unsigned)x[8],a);break;
        case VM_SYS_DISPLAY_CONFIGURE:
#ifdef VM_TARGET_PI
            x[0]=(uint64_t)(int64_t)display_configure_pi(s->proc,a,x[1],x[2]);
#else
            x[0]=(uint64_t)(int64_t)-95;
#endif
            break;
        case VM_SYS_CAPS:x[0]=proc_caps[s->proc];break;
        case VM_SYS_RESTRICT:if(a&~VM_CAP_ALL||a&~proc_caps[s->proc])x[0]=(uint64_t)-13;else{if(!(a&VM_CAP_NETWORK))vn_close_owner(&network,s->proc);if(!(a&VM_CAP_DISPLAY))display_release(s->proc);proc_caps[s->proc]=(unsigned)a;x[0]=0;}break;
        case VM_SYS_DHCP_START:case VM_SYS_DHCP_INFO:case VM_SYS_DHCP_STATIC:case VM_SYS_NET_STATS:{
            unsigned p=s->proc;int64_t r=-19;
            if(!(proc_caps[p]&VM_CAP_NETWORK)){x[0]=(uint64_t)-13;break;}
            if(!net_online()){x[0]=(uint64_t)r;break;}
            vd_poll(&network,tick);vt_poll(&network,tick);tcp_seed_pool();if(net_device_poll()){x[0]=(uint64_t)-5;break;}
            if(x[8]==VM_SYS_DHCP_START){uint32_t seed;int z=net_random((unsigned char*)&seed,sizeof(seed));r=z==(int)sizeof(seed)?vd_start(&network,seed,tick):z<0?z:-11;}
            else if(x[8]==VM_SYS_DHCP_STATIC){
#ifdef VM_TARGET_PI
                r=-95; /* no synthetic wired addresses on WLAN */
#else
                r=vd_static(&network);
#endif
            }
            else if(x[8]==VM_SYS_DHCP_INFO){struct vm_dhcp_info info;vd_info(&network,tick,&info);if(user_check(p,a,sizeof(info),1))r=-14;else{user_copy(p,a,&info,sizeof(info),1);r=0;}}
            else{struct vm_net_stats st={.rx=network.rx,.tx=network.tx,.dropped=network.dropped};for(unsigned j=0;j<VN_SOCKETS;j++)st.udp_open+=network.sockets[j].owner!=0;for(unsigned j=0;j<VN_TCP_SOCKETS;j++){unsigned state=network.tcp[j].state;st.tcp_open+=state==VT_OPEN;st.tcp_connecting+=state==VT_SYN_SENT||state==VT_SYN_RCVD;st.tcp_closing+=state==VT_LAST_ACK||state==VT_FIN_WAIT||state==VT_TIME_WAIT;st.tcp_error+=state==VT_ERROR;}if(user_check(p,a,sizeof(st),1))r=-14;else{user_copy(p,a,&st,sizeof(st),1);r=0;}}
            vd_poll(&network,tick);x[0]=(uint64_t)r;break;
        }
        case VM_SYS_TCP_CONNECT:case VM_SYS_TCP_STATUS:case VM_SYS_TCP_WRITE:case VM_SYS_TCP_READ:case VM_SYS_TCP_CLOSE:case VM_SYS_TCP_LISTEN:case VM_SYS_TCP_ACCEPT:case VM_SYS_TCP_DRAIN:{
            unsigned p=s->proc;int64_t r=-19;
            if(!(proc_caps[p]&VM_CAP_NETWORK)){x[0]=(uint64_t)-13;break;}
            if(!net_online()){x[0]=(uint64_t)r;break;}
            vd_poll(&network,tick);vt_poll(&network,tick);tcp_seed_pool();if(net_device_poll()){x[0]=(uint64_t)-5;break;}
            if(x[8]==VM_SYS_TCP_CONNECT){if(a>UINT32_MAX||x[1]>65535)r=-22;else{uint32_t seed[2];int z=net_random((unsigned char*)seed,sizeof(seed));r=z==(int)sizeof(seed)?vt_connect(&network,p,(uint32_t)a,(unsigned)x[1],seed[0],seed[1]):z<0?z:-11;}}
            else if(x[8]==VM_SYS_TCP_LISTEN)r=a>65535?-22:vt_listen(&network,p,(unsigned)a);
            else if(x[8]==VM_SYS_TCP_ACCEPT)r=vt_accept(&network,p,a);
            else if(x[8]==VM_SYS_TCP_DRAIN)r=vt_drain(&network,p,a);
            else if(x[8]==VM_SYS_TCP_STATUS)r=vt_status(&network,p,a);
            else if(x[8]==VM_SYS_TCP_CLOSE)r=vt_close(&network,p,a);
            else if(x[2]>VM_TCP_IO_MAX)r=-22;
            else if(x[2]&&user_check(p,x[1],(unsigned)x[2],x[8]==VM_SYS_TCP_READ))r=-14;
            else{uint8_t bytes[VM_TCP_IO_MAX];unsigned len=(unsigned)x[2];if(x[8]==VM_SYS_TCP_WRITE){if(len)user_copy(p,x[1],bytes,len,0);r=vt_write(&network,p,a,bytes,len);}else{r=vt_read(&network,p,a,bytes,len);if(r>0)user_copy(p,x[1],bytes,(unsigned)r,1);}}
            vt_poll(&network,tick);x[0]=(uint64_t)r;break;
        }
        case VM_SYS_NET_INFO:case VM_SYS_UDP_BIND:case VM_SYS_UDP_CLOSE:case VM_SYS_UDP_SEND:case VM_SYS_UDP_RECV:{
            unsigned p=s->proc;int64_t r=-19;
            if(!(proc_caps[p]&VM_CAP_NETWORK)){x[0]=(uint64_t)-13;break;}
            if(!net_online()){x[0]=(uint64_t)r;break;}vd_poll(&network,tick);vt_poll(&network,tick);tcp_seed_pool();if(net_device_poll()){x[0]=(uint64_t)-5;break;}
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
        case 42:case 43:{int64_t r=file_syscall(i,x[8],a,x[1],x[2]);if(r==-11&&a<VF_FDS&&sv_isstream(fds[s->proc].fd[a].node)&&!pf_get(&posix_fds,&fds[s->proc],s->proc,(unsigned)a)->nonblock){services.pipe_waits++;return PIPE_WAIT;}x[0]=(uint64_t)r;break;}
        case 40:case 41:case 44:case 45:case 46:case 47:case 48:case 49:case 50:case 51:case 52:case 53:case 54:case 55:case 56:case 57:case 58:case 59:case VM_SYS_READDIR_STAT:case VM_SYS_OPEN_COMPAT:case VM_SYS_CHMOD:case VM_SYS_STAT:case VM_SYS_FSTAT:case VM_SYS_FDATASYNC:case VM_SYS_MOUNT_DISK:case VM_SYS_LINK:case VM_SYS_SYMLINK:case VM_SYS_READLINK:case VM_SYS_LSTAT:case VM_SYS_CHDIR:case VM_SYS_GETCWD:case VM_SYS_ISATTY:case VM_SYS_TTY_GETSIZE:case VM_SYS_TTY_SETSIZE:case VM_SYS_TTY_GETATTR:case VM_SYS_TTY_SETATTR:x[0]=(uint64_t)file_syscall(i,x[8],a,x[1],x[2]);break;
        default:x[0]=(uint64_t)-38;break;
    }return READY;
}
static int fs_queued_op(uint64_t op) {
#ifdef VM_TARGET_PI
    if (op==VM_SYS_WIFI_INIT || (op >= VM_SYS_WIFI_STATUS && op <= VM_SYS_WIFI_LEAVE)) return 1;
#endif
    return op==VM_SYS_CHMOD||op==VM_SYS_LOCAL_PEERCRED||op==VM_SYS_SPAWN_EXPLICIT||op==VM_SYS_FILE_MAP_PRIVATE||(op>=VM_SYS_LOCAL_CREATE&&op<=VM_SYS_LOCAL_NAME)||(op>=VM_SYS_EVENTFD&&op<=VM_SYS_TIMERFD_GET)||op==VM_SYS_THREAD_EXIT||op==VM_SYS_MAP_ANY||op==VM_SYS_MAP_ANON||op==VM_SYS_UNMAP||op==VM_SYS_PROTECT||(op>=VM_SYS_POSIX_SOCKETPAIR&&op<=VM_SYS_NETFD_SETOPT) || op==VM_SYS_POSIX_PIPE2 || op==VM_SYS_POSIX_FORK || op==VM_SYS_POSIX_EXEC || op==VM_SYS_POSIX_DUP || op==VM_SYS_POSIX_FCNTL || op==VM_SYS_POSIX_POLL || op==VM_SYS_POWER || op==VM_SYS_OPEN_COMPAT || op==VM_SYS_READDIR_STAT || (op >= 40 && op <= 46) || (op >= 49 && op <= 61) ||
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
            vb_defer(1);
#endif
        state = user_svc((unsigned)thread, ticks());
#ifdef VM_IO_CANCEL_TEST
        vb_defer(0);
        fs_current_thread = -1;
#endif
        fs_active = 0;
    }
    while (fs_pending_close) {
        unsigned proc = (unsigned)__builtin_ctzll(fs_pending_close);
        pf_close_all(&posix_fds,&services,&fds[proc],proc);sv_proc_close(&services, &fds[proc], proc);
        fs_pending_close &= ~(UINT64_C(1) << proc);
    }
    fs_completed++;
    if (slot->cancelled) {
        slot->status = 128 + (int)slot->cancelled;
        slot->state = DONE;
        finish_task((unsigned)thread);
    } else if (state == READY) enqueue((unsigned)thread);
    else if (state == PIPE_WAIT) slot->state = state;
    else if (state == DONE) {slot->state=DONE;finish_task((unsigned)thread);}
    else fail("unexpected filesystem result");
}

static enum vm_state svc(unsigned i,unsigned cpu,uint64_t tick){
    uint64_t op = threads[i].ctx.c.x[8];
    if (op==VM_SYS_FUTEX_WAIT||op==VM_SYS_FUTEX_WAKE||op==VM_SYS_FUTEX_WAIT_LOCAL||op==VM_SYS_FUTEX_WAKE_LOCAL||op==VM_SYS_FUTEX_REQUEUE_PRIVATE)return futex_svc(i,tick);
    if(phase==2&&(op==VM_SYS_THREAD_CLONE||op==VM_SYS_THREAD_SETTID)){
        uint64_t *x=threads[i].ctx.c.x,a=x[0];unsigned p=sched.thread[i].proc;
        if(op==VM_SYS_THREAD_CLONE)x[0]=(uint64_t)thread_clone(i,a,cpu);
        else if(a&&(a%4||prefault_user(p,a,4,1,cpu)))x[0]=(uint64_t)-14;
        else{clear_tid[i]=a;x[0]=thread_tid(i);}
        return READY;
    }
    if(phase==2&&(op==VM_SYS_MAP_ANY||op==VM_SYS_MAP_ANON||op==VM_SYS_UNMAP||op==VM_SYS_PROTECT)){
        if(!fs_active&&!fs_waiters.count&&!fs_pending_close)
            return user_svc(i,tick);
        return queue_fs_svc(i);
    }
    /* Native VM operations must work in both the regression and production
     * EL0 phases. All enter here under the scheduler lock, after switching
     * to the kernel page tables. Never defer these to the filesystem worker. */
    if(op==VM_SYS_PREFAULT&&phase==2){
        uint64_t *x=threads[i].ctx.c.x;
        x[0]=(uint64_t)(int64_t)(x[2]>1?-22:prefault_user(sched.thread[i].proc,x[0],x[1],(unsigned)x[2],cpu));
        return READY;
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
#ifndef VM_TARGET_PI
    life_last_tick=phase_start=ticks();
    life_progress=life_rescues=0;
#endif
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
    if(spawned!=n||forked!=n||joined!=n||waited!=2*n||execed!=n||stale_denied!=3*n||reused<3*n-(FIXTURE_CHILD_END-CHILD_FIRST)||pool.used||demand_faults-phase_demand!=n||cow_faults-phase_cow!=n||reclaimed-phase_reclaimed!=2*n+PARENTS||life_cpu_mask!=present_cpus)ok=0;
    puts("[LIFE] spawn=");dec(spawned);puts(" fork=");dec(forked);puts(" exec=");dec(execed);puts(" join=");dec(joined);puts(" wait=");dec(waited);puts(" stale rejected=");dec(stale_denied);puts(" reused=");dec(reused);puts("\n");
    puts("[LIFE] demand=");dec(demand_faults-phase_demand);puts(" COW=");dec(cow_faults-phase_cow);puts(" live pages=");dec(pool.used);puts(" reclaimed=");dec(reclaimed-phase_reclaimed);puts(" CPU mask=");hex(life_cpu_mask);puts("\n");
    puts(ok?"[LIFE] PASS mandatory lifecycle checks\n":"[LIFE] FAIL mandatory lifecycle checks\n");return ok;
}
static void initramfs_alias(const char *alias, const char *target) {
    if (vf_lookup(&vfs, target) < 0 || vf_lookup(&vfs, alias) >= 0) return;
    int entry = vf_add(&vfs, alias, VF_LNK, 0, vf_len(target));
    if (entry < 0) fail("initramfs alias");
    vf_copy(vfs.node[entry].link, target);
}
/* Expose installed VPKG3 active executables through /bin so every shell,
 * including Dash and other children, can resolve them via PATH. */
static void install_vpkg_aliases(void) {
    if (!disk.mounted) return;
    unsigned count = vfs.count;
    static const char prefix[] = "/disk/apps/";
    for (unsigned i = 0; i < count; i++) {
        if (vfs.node[i].type != VF_REG) continue;
        const char *path = vfs.node[i].path;
        unsigned p = 0;
        while (prefix[p] && path[p] == prefix[p]) p++;
        if (prefix[p]) continue;
        unsigned name_start = p;
        while (path[p] && path[p] != '/') p++;
        unsigned name_len = p - name_start;
        /* Expect /disk/apps/NAME/active exactly. */
        static const char suffix[] = "/active";
        unsigned q = 0;
        while (suffix[q] && path[name_start + name_len + q] == suffix[q]) q++;
        if (q != 7 || suffix[q] || name_len == 0 || name_len > 23) continue;
        if (vfs.node[i].size == 0 || vfs.node[i].size > 16) continue;
        char ver[24] = {0};
        if (storage_read(&disk, i, 0, (unsigned char *)ver, (unsigned)vfs.node[i].size)) continue;
        unsigned vn = 0;
        while (vn < vfs.node[i].size && ver[vn] && ver[vn] != '\n' && ver[vn] != '\r' && ver[vn] != ' ' && ver[vn] != '\t') vn++;
        if (!vn || vn > 15) continue;
        char target[VF_PATH], alias[VF_PATH];
        unsigned k = 0;
        for (unsigned j = 0; j < name_start; j++) target[k++] = prefix[j];
        for (unsigned j = 0; j < name_len; j++) target[k++] = path[name_start + j];
        target[k++] = '/';
        for (unsigned j = 0; j < vn; j++) target[k++] = ver[j];
        static const char mainpart[] = "/main";
        for (unsigned j = 0; mainpart[j]; j++) target[k++] = mainpart[j];
        target[k] = 0;
        if (k >= VF_PATH || vf_lookup(&vfs, target) < 0) continue;
        unsigned a = 0;
        static const char bindir[] = "/bin/";
        for (unsigned j = 0; bindir[j]; j++) alias[a++] = bindir[j];
        for (unsigned j = 0; j < name_len && a + 1 < VF_PATH; j++) alias[a++] = path[name_start + j];
        alias[a] = 0;
        if (vf_lookup(&vfs, alias) >= 0) continue;
        int entry = vf_add(&vfs, alias, VF_LNK, 0, k);
        if (entry >= 0) vf_copy(vfs.node[entry].link, target);
    }
}

static void start_userspace(void){
    /* All regression threads have exited, no CPU owns a user context. Keep
     * the scheduler lock held (never memset the lock), reset slot state. */
    services.tty_signal=vx_tty_signal;
#ifdef VM_TARGET_PI
    pi_hw_after=now()+frequency*2;
#endif
    phase=2;for(unsigned i=0;i<VM_THREADS;i++){reset_slot(i,0);life_close(&life[i]);}
    for(unsigned p=0;p<VM_PROCS;p++){proc_busy[p]=0;sched.proc[p]=(struct vm_proc){0};if(vm_live[p])fail("live task before init");}
    if(vf_add(&vfs,"/",VF_DIR,0,0)<0||vf_add(&vfs,"/bin",VF_DIR,0,0)<0||vf_add(&vfs,"/sbin",VF_DIR,0,0)<0||vf_add(&vfs,"/etc",VF_DIR,0,0)<0||vf_add(&vfs,"/dev",VF_DIR,0,0)<0||vf_add(&vfs,"/dev/console",VF_CON,0,0)<0||vf_add(&vfs,"/dev/null",VF_NULL,0,0)<0)fail("initramfs directories");
#ifdef VM_SELFHOST
    if(vf_add(&vfs,"/usr",VF_DIR,0,0)<0||vf_add(&vfs,"/usr/bin",VF_DIR,0,0)<0||vf_add(&vfs,"/usr/lib",VF_DIR,0,0)<0||vf_add(&vfs,"/usr/include",VF_DIR,0,0)<0||vf_add(&vfs,"/usr/include/vibecc",VF_DIR,0,0)<0)fail("SDK directories");
#endif
    if(vf_archive(&vfs,ramfs_start,(size_t)(ramfs_end-ramfs_start)))fail("initramfs format");
#ifdef VM_SELFHOST
    initramfs_alias("/bin/tcc","/usr/bin/cc");
    initramfs_alias("/bin/cc","/usr/bin/cc");
    initramfs_alias("/usr/bin/vpkg","/bin/vibepkg");
#endif
    initramfs_alias("/bin/desktop-demo", "/sbin/windowserver");
    initramfs_alias("/bin/vibeupdate", "/bin/vibepkg");
    if (vf_lookup(&vfs, "/bin/vibeutils") >= 0) {
        static const char *applets[] = {
            "ls","cat","echo","pwd","touch","mkdir","rmdir","rm","cp","mv","chmod",
            "grep","head","tail","wc","sort","uniq","cut","tr","tee","date","sleep",
            "seq","basename","dirname","printf","env","printenv","which","stat",
            "free","df","ps","sync","uname","uptime","true","false","clear","reset",
            "id","whoami","hostname","more","less"
        };
        for (unsigned i = 0; i < sizeof(applets)/sizeof(applets[0]); i++) {
            char alias[VF_PATH]; unsigned k = 0;
            static const char binpre[] = "/bin/";
            for (unsigned j = 0; binpre[j]; j++) alias[k++] = binpre[j];
            for (unsigned j = 0; applets[i][j] && k + 1 < VF_PATH; j++) alias[k++] = applets[i][j];
            alias[k] = 0;
            initramfs_alias(alias, "/bin/vibeutils");
        }
    }
#ifdef VM_TARGET_PI
    if (boot_volume.cache.dev.sectors) {
        vm_unlock(&sched);
        int result = fat32_mount(&boot_volume, &vfs);
        vm_lock(&sched);
        if (!result) puts("[FAT32] mounted /boot read-only\n");
        else vm_pi_log("[FAT32] boot volume unavailable (%d)\n", result);
    }
#endif
    int sr=storage_probe_status;if(!sr){int rr=tx_recover(&txn,&disk);if(rr<0){sr=rr;puts("[JBD2] recovery refused; code=");hex((uint64_t)(int64_t)rr);puts("\n");}else{if(rr){puts("[JBD2] recovery complete; committed=");dec(rr==2);puts("\n");}sr=storage_mount(&disk,&vfs);}}
#ifdef VM_TARGET_PI
    if(!sr){
        uint64_t newest=pi_wall_seconds();
        for(unsigned j=0;j<vfs.count;j++)if(disk.inode[j]){
            struct ex_inode in;if(!ex_inode_get(&disk.fs,disk.inode[j],&in)){
                if(in.mtime.seconds>0&&(uint64_t)in.mtime.seconds>newest&&(uint64_t)in.mtime.seconds<UINT32_MAX-86400u)newest=(uint64_t)in.mtime.seconds;
            }
        }
        pi_wall_seed=newest+1;pi_wall_anchor=now();
    }
#endif
    if(sr){puts("[STORAGE] EXT4 not mounted; code=");hex((uint64_t)(int64_t)sr);puts("\n");}
    else{
#ifdef VM_TARGET_PI
        puts("[STORAGE] SDHOST data partition online; sectors=");
#else
        puts("[STORAGE] VirtIO Block online; sectors=");
#endif
        dec((unsigned)disk.cache.dev.sectors);puts("\n[EXT4] mounted /disk read-only; block size=");dec(disk.fs.bs);puts("\n");int pr=persist_enable(&persistent,&disk,&vfs);if(!pr){puts("[PERSIST] fixed-file writes enabled; flush negotiated\n");int tr=tx_enable(&txn,&disk,&persistent);if(!tr)puts("[JBD2] metadata operations enabled; audited allocation\n");else {puts("[JBD2] create disabled; code=");hex((uint64_t)(int64_t)tr);puts("\n");}}else{puts("[PERSIST] read-only; code=");hex((uint64_t)(int64_t)pr);puts("\n");}}
#ifndef VM_TARGET_PI
    if(net_online()){
        struct vm_dhcp_info info;
        uint8_t mac[6];
        vd_info(&network,ticks(),&info);
        if(info.dns)
            (void)vn_route(&network,info.dns,mac);
        if(network.info.gateway)
            (void)vn_route(&network,network.info.gateway,mac);
    }
#endif
    install_vpkg_aliases();
    int idx=vf_lookup(&vfs,"/sbin/init");if(idx<0)fail("missing init");
    proc_busy[0]=1;sched.proc[0].threads=1;vm_live[0]=1;invalidate_asid(0);if(file_elf(0,0,&vfs.node[idx]))fail("init ELF");if(launch_request(0,0,"/sbin/init"))fail("init argv");launch_stack(0);vx_new(0);proc_caps[0]=VM_CAP_ALL;proc_umask[0]=022;stdio_open(0);enqueue(0);puts("[VFS] InitRAMFS mounted read-only; starting PID 1\n");ipi(present_cpus);
}
static void dispatch(unsigned cpu){
    int first=1;
#ifdef VM_TARGET_PI
    int usb_attempted = 0;
#endif
    for(;;){
        if(__atomic_load_n(&stop,__ATOMIC_ACQUIRE))park();
#ifdef VM_TARGET_PI
        /* Service control transfers without the scheduler lock. The DWC2
         * IRQ and all host-controller ownership stay on CPU0. */
        if (cpu == 0 && phase == 2) {
            if (!usb_attempted) {
                usb_attempted = 1;
                if (vb_pi_input.start()) puts("[PI] USB unavailable; serial console active\n");
            }
            pi_display_config_service();
            pi_flip_service();
            vb_pi_display.gpu_service();
            vm_lock(&sched);int console_visible=!display_owner && __atomic_load_n(&pi_flip,__ATOMIC_ACQUIRE)==PI_FLIP_IDLE;vm_unlock(&sched);
            vb_pi_display.console_service(console_visible);
            vb_pi_input.service();
            vm_lock(&sched);
            vb_pi_input.collect(display_owner != 0);
            vm_unlock(&sched);
            int hw_safe=now()>=pi_hw_after&&(desktop_auto?pi_first_frame:pi_console_usable);
            if(hw_safe&&pi_audio_requested){
                pi_audio_requested=0;puts("[PI-AUDIO] deferred init\n");
                int ar=vb_pi_audio.init(vb_pi_display.dma_channels());
                if(ar)vm_pi_log("[PI-AUDIO] HDMI audio unavailable (%d)\n",ar);
            }
            if(hw_safe&&pi_v3d_requested){
                pi_v3d_requested=0;puts("[PI-DISPLAY] deferred VideoCore IV probe\n");
                int gr=vb_pi_display.probe_v3d(0x80000,(uintptr_t)__bss_end);
                if(gr)vm_pi_log("[PI-DISPLAY] VideoCore IV probe unavailable (%d)\n",gr);
            }
            if (hw_safe&&pi_wifi_requested) {
                puts("[PI-WIFI] deferred init\n");
                pi_wifi_start();
            }
            pi_radio_service();
        }
#endif
#ifndef VM_TARGET_PI
        if(cpu==0&&vb_storage.online())vb_storage.notify();
#endif
        vm_lock(&sched);
        uint64_t tick = ticks();
        if (cpu == 0 && phase == 2) {
            vd_poll(&network,tick);
            vt_poll(&network,tick);
            tcp_seed_pool();net_device_poll();
            display_poll();
#ifdef VM_TARGET_PI
            vb_pi_audio.service();
            vb_pi_input.collect(display_owner != 0);
#endif
        }
        wake(tick);
        if(cpu==0&&!phase&&(finished()||tick>2000)){
            if(!finished()){
                puts("[SMP] deadline ticks=");hex(tick);puts("\n");
                for(unsigned c=0;c<cpu_count;c++){
                    puts("[SMP] cpu=");dec(c);puts(" current_tid=");dec(sched.current[c]+1);
                    puts(" ready_mask=");hex(sched.runq[c]);puts("\n");
                }
                for(unsigned j=0;j<TEST_THREADS;j++){
                    struct vm_slot *t=&sched.thread[j];
                    if(t->state==DONE||t->state==FAULT)continue;
                    puts("[SMP] pending tid=");dec(j+1);puts(" state=");dec(t->state);
                    puts(" affinity=");hex(t->affinity);puts(" dispatch=");dec(t->dispatch);
                    puts(" irq=");dec(t->irq);puts("\n");
                }
                fail("regression deadline");
            }
            regression_ok=report();if(!regression_ok)fail("regression");start_lifecycle(tick);
        }
#ifndef VM_TARGET_PI
        if(cpu==0&&phase==1){
            tick=ticks();
            int expired=life_timeout(tick);
            /* Keep initial CPU coverage mandatory. After two seconds of
             * stalled progress let another vCPU claim a READY supervisor.
             * vm_claim already checks affinity and steals across queues. */
            if(tick-life_last_tick>=200 && life_cpu_mask==present_cpus){
                for(unsigned j=TEST_THREADS;j<CHILD_FIRST;j++){
                    struct vm_slot *t=&sched.thread[j];
                    if(t->state==READY && t->owner==-1 && t->queued>=0 && t->affinity!=present_cpus){
                        t->affinity=present_cpus;life_rescues++;
                        puts("[LIFE] relaxed READY affinity tid=");dec(j+1);puts("\n");
                    }
                }
            }
            if(life_finished()||expired){
                puts("[LIFE] elapsed ticks=");hex(tick-phase_start);
                puts(" stalled ticks=");hex(tick-life_last_tick);
                puts(" rescues=");dec(life_rescues);puts("\n");
#else
        if(cpu==0&&phase==1&&(life_finished()||tick-phase_start>2000)){
#endif
            if(!life_finished()){
                puts("[LIFE] deadline elapsed ticks=");hex(tick-phase_start);puts("\n");
                for(unsigned c=0;c<VM_CPUS;c++){
                    puts("[LIFE] cpu=");dec(c);puts(" current_tid=");dec(sched.current[c]+1);
                    puts(" ready_mask=");hex(sched.runq[c]);puts("\n");
                }
                for(unsigned k=TEST_THREADS;k<FIXTURE_CHILD_END;k++){
                    struct vm_slot *slot=&sched.thread[k];
                    if(slot->state==FREE)continue;
                    puts("[LIFE] tid=");dec(k+1);puts(" state=");dec(slot->state);
                    puts(" owner_plus_one=");dec(slot->owner+1);
                    puts(" affinity=");hex(slot->affinity);puts(" dispatch=");dec(slot->dispatch);
                    puts(" irq=");dec(slot->irq);puts(" deadline=");hex(slot->deadline);puts("\n");
                }
                life_report();fail("lifecycle deadline");
            }unsigned ok=life_report();if(!ok||!regression_ok)fail("lifecycle");puts("[SMP] PASS all mandatory checks\n");start_userspace();
        }
#ifndef VM_TARGET_PI
        }
#endif
        if(cpu==0&&phase==2)fs_worker();
        if(cpu==0&&phase==2&&!vm_live[0]&&(sched.thread[0].state==DONE||sched.thread[0].state==FAULT)
           && !shutdown_waiters()){
            if(sched.thread[0].state!=DONE||sched.thread[0].status)fail("init exit");if(persist_sync(&persistent,&disk))fail("persistent flush at shutdown");
            if (disk.mounted) {
#ifdef VM_TARGET_PI
                if (!fs_completed || fs_waiters.count || fs_pending_close) fail("filesystem worker regression");
                puts("[SDHOST] PASS deferred filesystem calls=");dec(fs_completed);
#else
                if (!fs_completed || !fs_wait_sleeps || !fs_wait_irqs ||
                    fs_waiters.count || fs_pending_close) fail("filesystem worker regression");
                puts("[BIO] PASS deferred filesystem calls=");dec(fs_completed);
                puts(" IRQ wakeups=");dec(fs_wait_irqs);
                puts(" WFI waits=");dec(fs_wait_sleeps);
#endif
                puts(" concurrent timer preemptions=");dec(fs_concurrent_ticks);puts("\n");
            }
            for(unsigned j=0;j<PF_COUNT;j++)if(posix_fds.ofd[j].refs)fail("file description leak");
            for(unsigned j=0;j<SV_PIPES;j++)if(services.pipes[j].readers||services.pipes[j].writers)fail("pipe leak");for(unsigned j=0;j<SV_PTYS;j++)if(services.ptys[j].refs[0]||services.ptys[j].refs[1])fail("pty leak");for(unsigned j=0;j<SL_PAIRS;j++)if(services.sockets[j].refs[0]||services.sockets[j].refs[1])fail("socket leak");for(unsigned j=0;j<SM_FILES;j++)if(services.memory[j].refs)fail("memfd leak");for(unsigned j=0;j<NF_FILES;j++)if(services.internet[j].refs)fail("netfd leak");for(unsigned j=0;j<ND_FILES;j++)if(services.notify[j].refs)fail("notify leak");for(unsigned j=0;j<SV_PORTS;j++)if(services.names.ports[j].owner)fail("port leak");puts("[SERVICES] PASS resource cleanup\n[USER] PASS clean shutdown\n");
            for(unsigned j=0;j<VN_SOCKETS;j++)if(network.sockets[j].owner)fail("network handle leak");if(display_owner)fail("display owner leak");
            if (pool.used) fail("frame leak at shutdown");
            if (adopted_tasks) {
                if (reaped_orphans < adopted_tasks) fail("orphan leak");
                puts("[MACH] PASS orphan adoption and reaping; adopted=");
                dec(adopted_tasks);puts("\n");
            }
            if (block_service && vk_release(block_service)) fail("block reference release");
            vk_shutdown(&board.registry);
#ifdef VM_TARGET_PI
            vb_pi_audio.shutdown();
            vb_pi_net.shutdown();
            vb_pi_input.stop();
            puts("[PI] HALTED\n");
#endif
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
        if(phase==2&&i>=0&&!sched.thread[i].cancelled){
            vx_deliver((unsigned)i,cpu);
            if(vx[i].stopped&&!sched.thread[i].cancelled){
                if(vm_release(&sched,cpu,(unsigned)i,READY))fail("job stop");wake(ticks());vm_unlock(&sched);continue;
            }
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
#ifndef VM_TARGET_PI
        /* Bound polling of an empty queue while the other vCPUs advance. */
        if(phase<2 && i<0)idle=frequency/2000+1;
#endif
        vm_unlock(&sched);
        if(first){
            while(__atomic_load_n(&boot_claimed,__ATOMIC_ACQUIRE)!=present_cpus)asm volatile("yield");
            first=0;
#ifdef VM_BIO_TEST
            if (cpu == 0) bio_test_timeout();
#endif
        }
        if(i<0){
            if (idle) {
                int pending=sleep_until_irq(idle);
                if(pending==1)core_ipi[cpu]++;
            }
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
        }else if(event==2&&(irq==1||irq>=1020
#ifndef VM_TARGET_PI
                          ||(vb_storage.online()&&irq==(int)vb_storage.irq())
#endif
#ifdef VM_TARGET_PI
                          || irq == VB_PI_USB_IRQ
#endif
                          )){if(irq==1)core_ipi[cpu]++;}
        else if(event==1&&((esr>>26)&63)==0x15&&(esr&0xffff)==0)state=svc((unsigned)i,cpu,ticks());
        else if(phase==2&&event==1&&(esr>>26)==0x15&&(esr&0xffff)==2){if(vx_return((unsigned)i))state=FAULT;}
        else if(event==1&&resolve_fault(s->proc,far,esr,cpu))state=READY;
        else{
            threads[i].esr=esr;threads[i].far=far;state=FAULT;
            unsigned sig=vx_fault_sig((unsigned)i);
            if(phase==2&&vx[i].action[sig].handler>1&&!(vx[i].blocked&VX_BIT(sig))&&!vx_queue((unsigned)i,sig,0,1,0))state=READY;
        }
        if((state==DONE||state==FAULT)&&syncobj.owner==i)vm_mutex_unlock(&sched,&syncobj,(unsigned)i);
        if(vm_release(&sched,cpu,(unsigned)i,state)){vm_unlock(&sched);fail("ownership invariant");}
        if (state == DONE || state == FAULT) finish_task((unsigned)i);
        wake(ticks());vm_unlock(&sched);
    }
}
void secondary_main(unsigned cpu){mmu_on();platform_irq_cpu(cpu);__atomic_fetch_or(&online,1u<<cpu,__ATOMIC_ACQ_REL);while(!__atomic_load_n(&started,__ATOMIC_ACQUIRE))asm volatile("yield");bio_smp_test(cpu);dispatch(cpu);}
void primary_main(unsigned cpu, uintptr_t dtb){
    if(!vb_valid(&bios))park();
    bios.console_init();
#ifdef VM_TARGET_PI
    if(!vb_pi_drivers_valid())fail("VibeBIOS Pi driver ABI");
    puts("[VibeBIOS] Pi platform + net + storage + audio + display + input + entropy ABI v1 ready\n");
#else
    if(!vb_devices_valid(&bios_devices))fail("VibeBIOS device ABI");
    if(!vb_drivers_valid(&vb_net,&vb_audio,&vb_storage))fail("VibeBIOS drivers ABI");
    puts("[VibeBIOS] net + storage + audio ABI v1 ready\n");
    if(!vb_io_valid(&vb_display,&vb_input))fail("VibeBIOS IO ABI");
    puts("[VibeBIOS] display + input ABI v1 ready\n");
    puts("[VibeBIOS] external object + devices v1 ready\n");
#endif
    puts("[VibeBIOS] v1 ");puts(bios.name);puts("\n");
    puts("[SMP] VibeMach Native " VM_VERSION " asynchronous block transport\n");
    frequency=bios.frequency();if(frequency<100)fail("timer frequency");quantum=frequency/100;
    /* With stage-1 translation disabled, EL1 data accesses can have Device
     * attributes. An unaligned store emitted by the compiler during vm_init
     * then raises an alignment abort. Only construct aligned descriptors
     * before enabling Normal RAM mappings; initialize scheduler afterwards. */
    tables();mmu_on();puts("[SMP] MMU on\n");
    vm_init(&sched);puts("[SMP] scheduler initialized\n");
    bios.irq_init(dtb);
    platform_irq_cpu(cpu);
#ifdef VM_TARGET_PI
    puts("[PI] BCM2836 local interrupts ready\n");
#else
    puts("[SMP] GIC ready\n");
    puts("[QEMU] virtual timer ready\n");
#endif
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
    __atomic_store_n(&online,1,__ATOMIC_RELEASE);
#ifdef VM_TARGET_PI
    cpu_count = VM_CPUS;
    for (unsigned c = 1; c < cpu_count; c++) bios.cpu_start(c,pa(secondary_entry));
#else
    /* QEMU returns INVALID_PARAMS for an absent affinity. */
    cpu_count = 1;
    for (unsigned c = 1; c < VM_CPUS; c++) {
        long rc = bios.cpu_start(c,pa(secondary_entry));
        if (rc == -2) break;
        if (rc) {
            puts("[SMP] CPU_ON rc=");hex((uint64_t)rc);puts("\n");
            fail("PSCI CPU_ON");
        }
        cpu_count++;
    }
#endif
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
#ifdef VM_AUDIO_TEST
    static const int16_t silence[VM_AUDIO_FRAMES*2];
    if(vb_audio.status()!=1 || vb_audio.submit(silence,1)!=-22)fail("audio format");
    uint64_t deadline=now()+frequency*4;
    for(unsigned n=0;n<12;){
        vb_audio.poll();
        int rc=vb_audio.submit(silence,sizeof silence);
        if(!rc)n++;
        else if(rc!=-11 || now()>deadline)fail("audio queue");
    }
    puts("[AUDIO] PASS 12 PCM blocks, four-slot ring reused\n");
#endif
    bio_smp_test(0);
#ifndef VM_TARGET_PI
    vb_storage.set_wait(fs_block_wait);
#endif
    ipi(present_cpus);dispatch(0);

}

