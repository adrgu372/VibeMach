#ifndef VIBEMACH_VM_CALLS_H
#define VIBEMACH_VM_CALLS_H

/* Native fixed-address anonymous mapping ABI, not POSIX mmap yet. */
enum vm_memory_call {
    VM_SYS_MAP_ANON = 20,
    VM_SYS_UNMAP = 21,
    VM_SYS_PROTECT = 22,
    VM_SYS_PREFAULT = 145,
};
enum vm_memory_protection { VM_PROT_READ = 4, VM_PROT_WRITE = 2, VM_PROT_NONE = 8 };
#define VM_ANON_BASE 0x80040000ULL
#define VM_ANON_PAGES 64u
#define VM_ANON_PAGE_BYTES 4096u
/* The LibGC region is 32 GiB aligned. Only a bounded prefix past
 * its 4 GiB low guard has page tables. No physical RAM is precommitted. */
#define VM_GC_REGION_BASE (32ULL << 30)
#define VM_GC_BASE (VM_GC_REGION_BASE + (4ULL << 30))
#define VM_GC_PAGES 8192u
#define VM_GC_END (VM_GC_BASE + (uint64_t)VM_GC_PAGES * VM_ANON_PAGE_BYTES)
/* Additional non-contiguous arena; legacy addresses remain valid. */
#define VM_ANON_EXT_BASE 0x82000000ULL
#define VM_ANON_EXT_PAGES 49152u /* 192 MiB, demand paged */

#endif
