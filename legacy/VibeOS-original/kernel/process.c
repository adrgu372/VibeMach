/*
 * VibeOS Process Management
 *
 * Preemptive multitasking - timer IRQ forces context switches.
 * Programs run in kernel space and call kernel functions directly.
 * No memory protection, but full preemption via timer interrupt.
 */

#include "process.h"
#include "mach.h"
#include "elf.h"
#include "vfs.h"
#include "memory.h"
#include "string.h"
#include "printf.h"
#include "kapi.h"
#include "hal/hal.h"
#include <stddef.h>

// Process table
static process_t proc_table[MAX_PROCESSES];
/* Only opted-in children get a private API copy. No global terminal hooks. */
static kapi_t remote_api[MAX_PROCESSES];
static int remote_eof(void) { return -1; }
static int remote_no_key(void) { return 0; }
static int remote_no_exec(const char *p) { (void)p; return -1; }
static int remote_no_exec_args(const char *p, int n, char **a) { (void)p; (void)n; (void)a; return -1; }
static void remote_no_clear(void) {}
static void remote_no_cursor(int r, int c) { (void)r; (void)c; }
static void remote_no_enable(int e) { (void)e; }
static void remote_no_color(uint32_t f, uint32_t b) { (void)f; (void)b; }

static int current_pid = -1;  // -1 means kernel/shell is running
static int next_pid = 1;
/* Experimental single-core wait queues and bounded-aging priorities.
 * This does not make legacy KAPI functions reentrant. */
static uint8_t sched_prio[MAX_PROCESSES];
static uint32_t sched_age[MAX_PROCESSES], wait_port[MAX_PROCESSES];
static uint64_t wait_deadline[MAX_PROCESSES], run_ticks[MAX_PROCESSES];
static uint8_t wait_active[MAX_PROCESSES];
static void sched_reset(int i) {
    sched_prio[i]=1; sched_age[i]=0; wait_port[i]=0;
    wait_deadline[i]=run_ticks[i]=0; wait_active[i]=0;
}
static void sched_wake(void) {
    if(!mach_experimental()) return;
    uint64_t now=hal_timer_get_ticks();
    for(int i=0;i<MAX_PROCESSES;i++) {
        if(!wait_active[i])continue;
        if(proc_table[i].state!=PROC_STATE_BLOCKED){wait_active[i]=0;continue;}
        if(now>=wait_deadline[i] || (wait_port[i] && mach_port_pending((uint32_t)proc_table[i].pid,wait_port[i])!=0)) {
            wait_active[i]=0; proc_table[i].state=PROC_STATE_READY;
        }
    }
}
void mach_sched_tick(void) {
    if(current_pid>=0 && proc_table[current_pid].state==PROC_STATE_RUNNING)run_ticks[current_pid]++;
    sched_wake();
}
static int sched_pick(int start,int skip) {
    int best=-1;uint32_t best_score=0;
    for(int n=0;n<MAX_PROCESSES;n++) {
        int i=(start+n)%MAX_PROCESSES;
        if(i==skip || proc_table[i].state!=PROC_STATE_READY)continue;
        if(!proc_table[i].context.sp || !proc_table[i].context.pc)continue;
        if(!mach_experimental())return i;
        if(sched_age[i]<1000000u)sched_age[i]++;
        uint32_t score=sched_age[i]+2u*sched_prio[i];
        if(best<0 || score>best_score){best=i;best_score=score;}
    }
    if(best>=0)sched_age[best]=0;
    return best;
}
int mach_set_priority(unsigned p) {
    if(!mach_experimental()||current_pid<0||p>2)return -1;
    uint64_t flags;asm volatile("mrs %0, daif; msr daifset, #2":"=r"(flags)::"memory");
    sched_prio[current_pid]=(uint8_t)p;
    asm volatile("msr daif, %0"::"r"(flags):"memory");return 0;
}
int mach_task_stats(unsigned i,uint32_t *pid,unsigned *priority,uint64_t *ticks) {
    if(i>=MAX_PROCESSES || !pid || !priority || !ticks)return -1;
    uint64_t flags;asm volatile("mrs %0, daif; msr daifset, #2":"=r"(flags)::"memory");
    if(proc_table[i].state==PROC_STATE_FREE){asm volatile("msr daif, %0"::"r"(flags):"memory");return 0;}
    *pid=(uint32_t)proc_table[i].pid;*priority=sched_prio[i];*ticks=run_ticks[i];
    asm volatile("msr daif, %0"::"r"(flags):"memory");return 1;
}
int mach_wait_port(uint32_t port,uint64_t deadline) {
    if(!mach_experimental()||current_pid<0)return -1;
    int slot=current_pid;
    asm volatile("msr daifset, #2":::"memory");
    if(hal_timer_get_ticks()>=deadline || (port && mach_port_pending((uint32_t)proc_table[slot].pid,port)!=0)) {
        asm volatile("msr daifclr, #2":::"memory");return 0;
    }
    wait_port[slot]=port;wait_deadline[slot]=deadline;wait_active[slot]=1;
    proc_table[slot].state=PROC_STATE_BLOCKED;
    process_schedule(); /* resumes on message or timeout, not busy polling */
    return 0;
}
int mach_sleep_ticks(unsigned ticks) {
    if(!ticks||ticks>6000)return -1;
    return mach_wait_port(0,hal_timer_get_ticks()+ticks);
}

/* VIBE_MACH_STAGE1: no process_t ABI change. */
static unsigned char mach_optin[MAX_PROCESSES];
static uint32_t mach_switches[MAX_PROCESSES];
_Static_assert(offsetof(process_t,context)==0x50,"vectors.S process ABI");
_Static_assert(offsetof(cpu_context_t,fp_regs)==0x120,"vectors.S FP ABI");
_Static_assert(sizeof(cpu_context_t)==0x320,"vectors.S CPU ABI");
int mach_preempt_enable(int enabled) {
    if (!mach_experimental() || current_pid<0) return -1;
    uint64_t flags;
    asm volatile("mrs %0, daif\nmsr daifset, #2" : "=r"(flags) :: "memory");
    mach_optin[current_pid]=(enabled!=0);
    asm volatile("msr daif, %0" :: "r"(flags) : "memory");
    return 0;
}
uint32_t mach_preempt_count(void) {
    return current_pid<0?0:mach_switches[current_pid];
}

// Current process pointer - used by IRQ handler for preemption
// NULL means kernel is running (no process to save to)
process_t *current_process = NULL;

// Kernel context - saved when switching from kernel to a process
// This allows us to return to kernel (e.g., desktop running via process_exec)
// Global (not static) so vectors.S can access it for kernel->process IRQ switches
cpu_context_t kernel_context;

// Program load address - grows upward as we load programs
// Set dynamically based on heap_end
static uint64_t program_base = 0;
static uint64_t next_load_addr = 0;

// Align to 64KB boundary for cleaner loading
#define ALIGN_64K(x) (((x) + 0xFFFF) & ~0xFFFFULL)

// Program entry point signature
typedef int (*program_entry_t)(kapi_t *api, int argc, char **argv);

// Forward declarations
extern void process_entry_wrapper(void);
static void kill_children(int parent_pid);

void process_init(void) {
    // Clear process table
    for (int i = 0; i < MAX_PROCESSES; i++) {
        sched_reset(i);
        proc_table[i].state = PROC_STATE_FREE;
        proc_table[i].pid = 0;
        // Also clear context to prevent garbage
        memset(&proc_table[i].context, 0, sizeof(cpu_context_t));
    }
    current_pid = -1;
    current_process = NULL;
    next_pid = 1;
    mach_init();

    // Programs load right after the heap
    program_base = ALIGN_64K(heap_end);
    next_load_addr = program_base;

    printf("[PROC] Process subsystem initialized (max %d processes)\n", MAX_PROCESSES);
    printf("[PROC] Program load area: 0x%lx+\n", program_base);
    printf("[PROC] kernel_context at: 0x%lx\n", (uint64_t)&kernel_context);
}

// Find a free slot in the process table
static int find_free_slot(void) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].state == PROC_STATE_FREE) {
            return i;
        }
    }
    return -1;
}

process_t *process_current(void) {
    if (current_pid < 0) return NULL;
    return &proc_table[current_pid];
}

process_t *process_get(int pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].pid == pid && proc_table[i].state != PROC_STATE_FREE) {
            return &proc_table[i];
        }
    }
    return NULL;
}

// Get pointer to current_process pointer (for assembly IRQ handler)
process_t **process_get_current_ptr(void) {
    return &current_process;
}

int process_count_ready(void) {
    int count = 0;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].state == PROC_STATE_READY ||
            proc_table[i].state == PROC_STATE_RUNNING) {
            count++;
        }
    }
    return count;
}

int process_get_info(int index, char *name, int name_size, int *state) {
    if (index < 0 || index >= MAX_PROCESSES) return 0;
    process_t *p = &proc_table[index];
    if (p->state == PROC_STATE_FREE) return 0;

    // Copy name
    if (name && name_size > 0) {
        int len = strlen(p->name);
        if (len >= name_size) len = name_size - 1;
        for (int i = 0; i < len; i++) name[i] = p->name[i];
        name[len] = '\0';
    }

    // Return state
    if (state) *state = (int)p->state;

    return 1;
}

// Create a new process (load the binary but don't start it)
static int process_create_loaded(const char *path, int argc, char **argv,
                                 void (*pc)(char), void (*ps)(const char *),
                                 char *data,size_t size) {
    if (!path || argc<0 || argc>32 || (argc && !argv)) return -1;
    for (int i=0;i<argc;i++) if (!argv[i] || strlen(argv[i])>=256) return -1;
    if (elf_validate(data,size)!=0) return -1;
    const Elf64_Ehdr *eh=(const Elf64_Ehdr *)data;
    if (!eh->e_phnum || eh->e_phentsize!=sizeof(Elf64_Phdr) ||
        eh->e_phoff>size || eh->e_phnum>(size-eh->e_phoff)/sizeof(Elf64_Phdr)) return -1;
    uint64_t image_end=0;
    for (unsigned i=0;i<eh->e_phnum;i++) {
        Elf64_Phdr ph; memcpy(&ph,data+eh->e_phoff+i*sizeof(ph),sizeof(ph));
        if (ph.p_type!=PT_LOAD) continue;
        if (ph.p_filesz>ph.p_memsz || ph.p_offset>size || ph.p_filesz>size-ph.p_offset ||
            ph.p_vaddr>~0ull-ph.p_memsz) return -1;
        uint64_t end=ph.p_vaddr+ph.p_memsz;if(end>image_end)image_end=end;
    }
    if (!image_end) return -1;
    int slot=find_free_slot();
    if (slot<0) return -1;
    // Calculate how much memory the program needs
    uint64_t prog_size = elf_calc_size(data, size);
    if (prog_size == 0) {
        int err = elf_validate(data, size);
        printf("[PROC] Invalid ELF: %s (err=%d, size=%d)\n", path, err, (int)size);
        uint8_t *b = (uint8_t*)data;
        printf("[PROC] Header: %02x %02x %02x %02x %02x %02x %02x %02x\n",
               b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
        return -1;
    }

    // Align load address
    uint64_t load_addr = ALIGN_64K(next_load_addr);

    if (load_addr<program_base || load_addr-program_base>=64ull*1024*1024 ||
        (eh->e_type==ET_DYN?image_end:prog_size)>64ull*1024*1024-(load_addr-program_base)) return -1;
    // Load the ELF at this address
    elf_load_info_t info;
    if (elf_load_at(data, size, load_addr, &info) != 0) {
        printf("[PROC] Failed to load ELF: %s\n", path);
        return -1;
    }


    // Update next load address for future programs
    next_load_addr = ALIGN_64K(load_addr + info.load_size + 0x10000);

    // Set up process structure
    process_t *proc = &proc_table[slot];
    sched_reset(slot);
    mach_optin[slot]=0; mach_switches[slot]=0;
    proc->pid = next_pid++;
    strncpy(proc->name, path, PROCESS_NAME_MAX - 1);
    proc->name[PROCESS_NAME_MAX - 1] = '\0';
    proc->state = PROC_STATE_BLOCKED;
    proc->load_base = info.load_base;
    proc->load_size = info.load_size;
    proc->entry = info.entry;
    proc->parent_pid = current_pid>=0?proc_table[current_pid].pid:-1;
    proc->exit_status = 0;

    // Allocate stack
    /* A FREE slot cannot be executing on its old stack. */
    if (proc->stack_base) free(proc->stack_base);
    proc->stack_base = NULL;
    proc->stack_size = PROCESS_STACK_SIZE;
    proc->stack_base = malloc(proc->stack_size);
    if (!proc->stack_base) {
        printf("[PROC] Failed to allocate stack\n");
        proc->state = PROC_STATE_FREE;
        return -1;
    }

    // Initialize context
    // Stack grows down, SP starts at top (aligned to 16 bytes)
    uint64_t stack_top = ((uint64_t)proc->stack_base + proc->stack_size) & ~0xFULL;

    // Set up initial context for preemptive scheduling
    // pc = entry wrapper, parameters in callee-saved registers x19-x22
    memset(&proc->context, 0, sizeof(cpu_context_t));
    /* Copy argv onto child-owned stack; never retain caller stack pointers. */
    char *args[33];
    for (int i=argc-1;i>=0;--i) {
        size_t n=strlen(argv[i])+1;
        stack_top-=n;
        memcpy((void *)stack_top,argv[i],n);
        args[i]=(char *)stack_top;
    }
    args[argc]=NULL;
    stack_top=(stack_top-(argc+1)*sizeof(char *)) & ~0xFULL;
    memcpy((void *)stack_top,args,(argc+1)*sizeof(char *));
    proc->context.sp = stack_top;
    proc->context.pc = (uint64_t)process_entry_wrapper;  // Start here
    proc->context.pstate = 0x3c5;  // EL1h, DAIF masked (IRQs disabled initially)
    proc->context.x[19] = proc->entry;        // x19 = entry point
    proc->context.x[20] = (uint64_t)&kapi;    // x20 = kapi pointer
    if (pc && ps) {
        kapi_t *api = &remote_api[slot];
        *api = kapi;
        api->putc = api->stdio_putc = pc;
        api->puts = api->stdio_puts = ps;
        api->getc = api->stdio_getc = remote_eof;
        api->has_key = api->stdio_has_key = remote_no_key;
        api->clear = remote_no_clear;
        api->set_cursor = remote_no_cursor;
        api->set_cursor_enabled = remote_no_enable;
        api->set_color = remote_no_color;
        api->exec = api->spawn = remote_no_exec;
        api->exec_args = api->spawn_args = remote_no_exec_args;
        api->exec_remote = NULL;
        api->mach_launch_begin = NULL;
        api->mach_launch_step = NULL;
        api->mach_launch_cancel = NULL;
        proc->context.x[20] = (uint64_t)api;
    }
    proc->context.x[21] = (uint64_t)argc;     // x21 = argc
    proc->context.x[22] = stack_top;     // x22 = argv

    // printf("[PROC] Created process '%s' pid=%d at 0x%lx-0x%lx (slot %d)\n",
    //        proc->name, proc->pid, proc->load_base, proc->load_base + proc->load_size, slot);
    // printf("[PROC] Stack at 0x%lx-0x%lx\n",
    //        (uint64_t)proc->stack_base, (uint64_t)proc->stack_base + proc->stack_size);

    proc->state = PROC_STATE_READY;
    return proc->pid;
}

static int process_create_internal(const char *path, int argc, char **argv,
                                  void (*pc)(char), void (*ps)(const char *)) {
    if (!path || argc<0 || argc>32 || (argc && !argv)) return -1;

    // Find free slot
    if (find_free_slot() < 0) {
        printf("[PROC] No free process slots\n");
        return -1;
    }

    // Look up file
    vfs_node_t *file = vfs_lookup(path);
    if (!file) {
        printf("[PROC] File not found: %s\n", path);
        return -1;
    }

    if (vfs_is_dir(file)) {
        printf("[PROC] Cannot exec directory: %s\n", path);
        return -1;
    }

    size_t size = file->size;
    if (size == 0) {
        printf("[PROC] File is empty: %s\n", path);
        return -1;
    }

    // Read the ELF file
    char *data = malloc(size);
    if (!data) {
        printf("[PROC] Out of memory reading %s\n", path);
        return -1;
    }

    int bytes = vfs_read(file, data, size, 0);
    if (bytes != (int)size) {
        printf("[PROC] Failed to read %s\n", path);
        free(data);
        return -1;
    }

    int result=process_create_loaded(path,argc,argv,pc,ps,data,size);
    free(data);
    return result;
}

/* One bounded launch job, polled by the window manager between frames.
 * No yielding inside VFS/ELF, no concurrent accesses to shared FAT buffers.
 * Cache retains a single complete raw ELF, invalidated on VFS mutations. */
#define LAUNCH_MAX (2u*1024u*1024u)
#define LAUNCH_CHUNK (16u*1024u)
static struct {
    uint32_t owner;
    uint64_t epoch;
    size_t size, offset;
    char path[128];
    char *data;
} launch;
static void launch_drop(void) {
    if(launch.data) free(launch.data);
    memset(&launch,0,sizeof(launch));
}
static void launch_reap(uint32_t pid) {
    if(pid && launch.owner==pid) launch_drop();
}
static uint32_t launch_caller(void) {
    return current_pid<0?0:(uint32_t)proc_table[current_pid].pid;
}
int mach_launch_begin(const char *path) {
    uint32_t owner=launch_caller();
    if(!mach_experimental() || !owner || !path || launch.owner) return -1;
    size_t n=strlen(path);
    if(n<6 || n>=sizeof(launch.path) || strncmp(path,"/bin/",5)) return -1;
    /* Only plain names under /bin; no relative path, traversal or alias. */
    for(size_t i=5;i<n;i++) if(path[i]=='/' || path[i]=='\\') return -1;
    if(!strcmp(path+5,".") || !strcmp(path+5,"..")) return -1;
    uint64_t epoch=vfs_mutation_epoch();
    if(launch.data && launch.offset==launch.size && launch.epoch==epoch && !strcmp(launch.path,path)) {
        launch.owner=owner; return 0;
    }
    launch_drop();
    vfs_node_t *f=vfs_lookup(path);
    if(!f || !vfs_is_file(f) || !f->size || f->size>LAUNCH_MAX) return -1;
    launch.size=f->size; launch.data=malloc(launch.size);
    if(!launch.data) {launch_drop();return -1;}
    memcpy(launch.path,path,n+1);launch.epoch=epoch;launch.owner=owner;
    return 0;
}
int mach_launch_step(void) {
    uint32_t owner=launch_caller();
    if(!owner || launch.owner!=owner) return -1;
    if(launch.epoch!=vfs_mutation_epoch()) {launch_drop();return -2;}
    if(launch.offset<launch.size) {
        vfs_node_t *f=vfs_lookup(launch.path);
        if(!f || !vfs_is_file(f) || f->size!=launch.size) {launch_drop();return -2;}
        size_t n=launch.size-launch.offset;
        if(n>LAUNCH_CHUNK)n=LAUNCH_CHUNK;
        if(vfs_read(f,launch.data+launch.offset,n,launch.offset)!=(int)n) {launch_drop();return -3;}
        launch.offset+=n;
        return 0; /* defer ELF load to next UI iteration */
    }
    char *argv[]={launch.path};
    int pid=process_create_loaded(launch.path,1,argv,NULL,NULL,launch.data,launch.size);
    if(pid<=0) {launch_drop();return -4;}
    launch.owner=0; /* raw image becomes a bounded one-entry cache */
    return pid;
}
int mach_launch_cancel(void) {
    uint32_t owner=launch_caller();
    if(!owner || launch.owner!=owner)return -1;
    launch_drop();return 0;
}


int process_create(const char *path, int argc, char **argv) {
    return process_create_internal(path, argc, argv, NULL, NULL);
}

// Entry wrapper - called when a new process is switched to for the first time
// Parameters passed in callee-saved registers x19-x22 (preserved across context switch)
// x19 = entry, x20 = kapi, x21 = argc, x22 = argv
//
// MUST be naked to prevent GCC prologue from clobbering x19-x22!
/* Entry wrapper implemented in context.S. */

// Start a process (make it runnable)
int process_start(int pid) {
    process_t *proc = process_get(pid);
    if (!proc) return -1;

    if (proc->state != PROC_STATE_READY) {
        printf("[PROC] Process %d not ready (state=%d)\n", pid, proc->state);
        return -1;
    }

    printf("[PROC] Started '%s' pid=%d\n", proc->name, pid);
    return 0;  // Already ready, scheduler will pick it up
}

// Exit current process
void process_exit(int status) {
    // Disable IRQs during exit to prevent race with preemption
    asm volatile("msr daifset, #2" ::: "memory");

    if (current_pid < 0) {
        printf("[PROC] Exit called with no current process!\n");
        asm volatile("msr daifclr, #2" ::: "memory");
        return;
    }

    int slot = current_pid;
    process_t *proc = &proc_table[slot];
    printf("[PROC] Process '%s' (pid %d) exited with status %d\n",
           proc->name, proc->pid, status);

    // Kill all children of this process before exiting
    kill_children(proc->pid);

    launch_reap((uint32_t)proc->pid);
    mach_reap((uint32_t)proc->pid);
    mach_optin[slot]=0;
    proc->exit_status = status;
    proc->state = PROC_STATE_ZOMBIE;

    // Free stack - but we're still on it! Don't free yet.
    // The stack will be freed when the slot is reused.

    // Mark slot as free (simple cleanup for now)
    proc->state = PROC_STATE_FREE;

    // We're done with this process - switch back to kernel context
    // This MUST not return - we context switch away
    current_pid = -1;
    current_process = NULL;

    // Debug: verify kernel_context before switching
    printf("[PROC] Switching to kernel_context: pc=0x%lx sp=0x%lx pstate=0x%lx\n",
           kernel_context.pc, kernel_context.sp, kernel_context.pstate);

    // Sanity check kernel_context
    // Note: kernel code is in flash at 0x0, stack is near 0x5f000000
    if (kernel_context.pc == 0 || kernel_context.sp == 0) {
        printf("[PROC] ERROR: kernel_context appears corrupted!\n");
        printf("[PROC] This indicates memory corruption during process execution\n");
        while(1);  // Hang instead of crashing
    }

    // Switch directly back to kernel context
    // This will resume in process_exec_args() or process_schedule()
    // wherever the kernel was waiting
    // IRQs will be re-enabled when kernel re-enables them
    context_switch(&proc->context, &kernel_context);

    // Should never reach here
    printf("[PROC] ERROR: process_exit returned!\n");
    while(1);
}

// Yield - voluntarily give up CPU
void process_yield(void) {
    hal_usb_service();
    if (current_pid >= 0) {
        // Mark current process as ready
        process_t *proc = &proc_table[current_pid];
        proc->state = PROC_STATE_READY;
    }
    // Always try to schedule - even from kernel context
    // This lets programs started via process_exec() yield to spawned children
    process_schedule();
}

// Simple round-robin scheduler (for voluntary transitions like process_exec)
void process_schedule(void) {
    // Disable IRQs during scheduling to prevent race with preemption
    asm volatile("msr daifset, #2" ::: "memory");

    int old_pid = current_pid;
    process_t *old_proc = (old_pid >= 0) ? &proc_table[old_pid] : NULL;

    // Find next runnable process (round-robin)
    int start = (old_pid >= 0) ? old_pid + 1 : 0;
    sched_wake();
    int next = sched_pick(start,-1);

    if (next < 0) {
        // No runnable processes
        if (old_pid >= 0 && old_proc->state == PROC_STATE_RUNNING) {
            // Current process still running, keep it
            asm volatile("msr daifclr, #2" ::: "memory");  // Re-enable IRQs
            return;
        }
        // Return to kernel (if we were in a process, switch back to kernel)
        if (old_pid >= 0) {
            current_pid = -1;
            current_process = NULL;
            context_switch(&old_proc->context, &kernel_context);
            // When we return here, IRQs will be re-enabled below
        }
        // Already in kernel with nothing to run - sleep until next interrupt
        asm volatile("msr daifclr, #2" ::: "memory");  // Re-enable IRQs
        asm volatile("wfi");
        return;
    }

    if (next == old_pid && old_proc && old_proc->state == PROC_STATE_RUNNING) {
        // Same process and it's running - nothing to switch
        asm volatile("msr daifclr, #2" ::: "memory");  // Re-enable IRQs
        return;
    }

    if (next == old_pid && old_proc && old_proc->state == PROC_STATE_READY) {
        // Process yielded but it's the only one - sleep until interrupt
        old_proc->state = PROC_STATE_RUNNING;
        asm volatile("msr daifclr, #2" ::: "memory");  // Re-enable IRQs
        asm volatile("wfi");
        return;
    }

    // Switch to new process
    process_t *new_proc = &proc_table[next];

    if (old_proc && old_proc->state == PROC_STATE_RUNNING) {
        old_proc->state = PROC_STATE_READY;
    }

    new_proc->state = PROC_STATE_RUNNING;
    current_pid = next;
    current_process = new_proc;

    // Context switch!
    // If old_pid == -1, we're switching FROM kernel context
    // IRQs stay disabled - new process will enable them (entry_wrapper or return path)
    cpu_context_t *old_ctx = (old_pid >= 0) ? &old_proc->context : &kernel_context;

    // Debug: if switching from kernel, verify kernel_context after we return
    int was_kernel = (old_pid < 0);

    context_switch(old_ctx, &new_proc->context);

    // We return here when someone switches back to us
    // Verify kernel_context wasn't corrupted during process execution
    if (was_kernel) {
        if (kernel_context.pc < 0x40000000 || kernel_context.sp < 0x40000000) {
            printf("[PROC] WARNING: kernel_context corrupted after process ran!\n");
            printf("[PROC] pc=0x%lx sp=0x%lx\n", kernel_context.pc, kernel_context.sp);
        }
    }

    asm volatile("msr daifclr, #2" ::: "memory");  // Re-enable IRQs
}

// Execute and wait - creates a real process and waits for it to finish
static int process_exec_common(const char *path, int argc, char **argv,
                               void (*pc)(char), void (*ps)(const char *)) {
    // Create the process
    int pid = process_create_internal(path, argc, argv, pc, ps);
    if (pid < 0) {
        return pid;  // Error already printed
    }

    // Start it
    process_start(pid);

    // Find the slot for this process
    int slot = -1;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].pid == pid) {
            slot = i;
            break;
        }
    }

    if (slot < 0) {
        printf("[PROC] exec: process disappeared?\n");
        return -1;
    }

    // Wait for it to finish by yielding until it's done
    // The process is READY, we need to run the scheduler to let it execute
    while (proc_table[slot].state != PROC_STATE_FREE &&
           proc_table[slot].state != PROC_STATE_ZOMBIE) {
        process_schedule();
    }

    int result = proc_table[slot].exit_status;
    printf("[PROC] Process '%s' (pid %d) finished with status %d\n", path, pid, result);
    return result;
}

int process_exec_args(const char *path, int argc, char **argv) {
    return process_exec_common(path, argc, argv, NULL, NULL);
}
int process_exec_remote(const char *path, int argc, char **argv,
                        void (*pc)(char), void (*ps)(const char *)) {
    if (!pc || !ps || !path || argc < 1 || argc > 32 || !argv) return -1;
    return process_exec_common(path, argc, argv, pc, ps);
}

int process_exec(const char *path) {
    char *argv[1] = { (char *)path };
    return process_exec_args(path, 1, argv);
}

// Called from IRQ handler for preemptive scheduling
// Just updates current_process - IRQ handler does the actual context switch
void process_schedule_from_irq(void) {
    /* In experimental mode, only interrupt an explicitly opted-in task in its
     * own ELF image. Never preempt the shell or legacy kernel/KAPI execution.
     * This is a cooperative contract, not an EL0 security boundary. */
    if (mach_experimental()) {
        if (current_pid<0 || !mach_optin[current_pid]) return;
        process_t *p=&proc_table[current_pid];
        uint64_t pc=p->context.pc;
        if (pc<p->load_base || pc-p->load_base>=p->load_size) return;
    }
    // Check how many processes are ready to run
    int ready_count = process_count_ready();

    // If kernel is running (current_pid == -1), we should switch to ANY ready process
    // If a process is running, we only switch if there's another ready process
    if (current_pid >= 0 && ready_count <= 1) {
        return;  // Only one process, no point switching
    }
    if (current_pid < 0 && ready_count == 0) {
        return;  // Kernel running, no processes to switch to
    }

    // Find next runnable process (round-robin)
    int old_slot = current_pid;
    int start = (old_slot >= 0) ? old_slot + 1 : 0;

    int idx=sched_pick(start,old_slot);
    if (idx>=0) {
        if (proc_table[idx].state == PROC_STATE_READY) {
            // Found a different process to switch to
            if (idx != old_slot) {
                // Safety check: verify process has valid context
                process_t *new_proc = &proc_table[idx];
                if (new_proc->context.sp == 0 || new_proc->context.pc == 0) {
                    return;  // Invalid context
                }

                // Mark old process as ready (it was running)
                if (old_slot >= 0 && proc_table[old_slot].state == PROC_STATE_RUNNING) {
                    proc_table[old_slot].state = PROC_STATE_READY;
                }

                if (mach_experimental() && old_slot>=0) mach_switches[old_slot]++;
                // Switch to new process
                proc_table[idx].state = PROC_STATE_RUNNING;
                current_pid = idx;
                current_process = new_proc;

                // Memory barrier to ensure current_process is visible to IRQ handler
                asm volatile("dsb sy" ::: "memory");
            }
            return;
        }
    }
}

// Kill all children of a process (recursive)
static void kill_children(int parent_pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].state != PROC_STATE_FREE &&
            proc_table[i].parent_pid == parent_pid) {
            int child_pid = proc_table[i].pid;
            // First kill grandchildren recursively
            kill_children(child_pid);
            // Then kill this child (skip if it's current process)
            if (i != current_pid) {
                printf("[PROC] Killing child '%s' (pid %d, parent %d)\n",
                       proc_table[i].name, child_pid, parent_pid);
                if (proc_table[i].stack_base) {
                    free(proc_table[i].stack_base);
                    proc_table[i].stack_base = NULL;
                }
                launch_reap((uint32_t)proc_table[i].pid);
                mach_reap((uint32_t)proc_table[i].pid);
                mach_optin[i]=0;
                proc_table[i].state = PROC_STATE_FREE;
                proc_table[i].pid = 0;
            }
        }
    }
}

// Kill a process by PID
int process_kill(int pid) {
    // Don't allow killing kernel (pid would be invalid anyway)
    if (pid <= 0) {
        printf("[PROC] Cannot kill pid %d\n", pid);
        return -1;
    }

    // Find the process
    int slot = -1;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (proc_table[i].pid == pid && proc_table[i].state != PROC_STATE_FREE) {
            slot = i;
            break;
        }
    }

    if (slot < 0) {
        printf("[PROC] Process %d not found\n", pid);
        return -1;
    }

    process_t *proc = &proc_table[slot];

    // Don't allow killing the current process this way - use exit() instead
    if (slot == current_pid) {
        printf("[PROC] Cannot kill current process (use exit)\n");
        return -1;
    }

    printf("[PROC] Killing process '%s' (pid %d)\n", proc->name, pid);

    // First kill all children of this process
    kill_children(pid);

    // Free the process memory
    if (proc->stack_base) {
        free(proc->stack_base);
        proc->stack_base = NULL;
    }

    launch_reap((uint32_t)proc->pid);
    mach_reap((uint32_t)proc->pid);
    mach_optin[slot]=0;
    // Mark slot as free
    proc->state = PROC_STATE_FREE;
    proc->pid = 0;

    return 0;
}
