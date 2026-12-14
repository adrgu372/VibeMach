/* QEMU virt direct boot, ARM64 Image header, no Raspberry Pi boot changes. */
.section .text.boot,"ax"
.global _start
_start:
    b primary
    nop
    .quad 0x80000
    .quad __bss_end - _start
    .quad 0xa
    .quad 0,0,0
    .word 0x644d5241
    .word 0
primary:
    mov x19,x0 /* QEMU passes the physical DTB address in x0. */
    msr daifset,#15
    mrs x0,CurrentEL
    cmp x0,#4
    b.ne halt
    ldr x0,=__bss_start
    ldr x1,=__bss_end
1:  cmp x0,x1
    b.hs 2f
    stp xzr,xzr,[x0],#16
    b 1b
2:  mov x0,#0
    b setup
.global secondary_entry
secondary_entry:
    msr daifset,#15
    mrs x0,mpidr_el1
    and x0,x0,#255
setup:
    cmp x0,#4
    b.hs halt
    msr spsel,#1
    ldr x1,=cpu_stacks
    add x2,x0,#1
    add x1,x1,x2,lsl #14
    mov sp,x1
    ldr x1,=vectors
    msr vbar_el1,x1
    mov x1,#0x300000
    msr cpacr_el1,x1
    msr tpidrro_el0,xzr
    isb
    cbnz x0,3f
    mov x1,x19
    bl primary_main
    b halt
3:  bl secondary_main
halt:
    wfe
    b halt
.balign 2048
vectors:
.macro vec handler
    b \handler
    .balign 128
.endm
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec native_trap_sync
    vec native_trap_irq
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
    vec fatal_vector
fatal_vector:
    msr daifset,#15
    mrs x0,esr_el1
    mrs x1,far_el1
    mrs x2,elr_el1
    bl fatal_exception
    b halt
.section .bss.stacks,"aw",%nobits
.balign 4096
cpu_stacks: .skip 65536
.size cpu_stacks, .-cpu_stacks
