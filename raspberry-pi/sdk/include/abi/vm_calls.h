#ifndef VIBEMACH_VM_CALLS_H
#define VIBEMACH_VM_CALLS_H

/* Native fixed-address anonymous mapping ABI, not POSIX mmap yet. */
enum vm_memory_call {
    VM_SYS_MAP_ANON = 20,
    VM_SYS_UNMAP = 21,
    VM_SYS_PROTECT = 22,
};
enum vm_memory_protection { VM_PROT_READ = 4, VM_PROT_WRITE = 2 };
#define VM_ANON_BASE 0x80040000ULL
#define VM_ANON_PAGES 64u
#define VM_ANON_PAGE_BYTES 4096u

#endif
