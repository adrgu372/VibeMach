/* ARM64 Image header used by QEMU direct boot and Raspberry Pi firmware. */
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
    mov x19,x0 /* The bootloader passes the physical DTB address in x0. */
    msr daifset,#15
#ifdef VM_TARGET_PI
    /* A firmware stub may enter the primary and secondary cores at EL2. */
    adr x15,.Lpi_primary
    b .Lpi_el1
.Lpi_primary:
#endif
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
#ifdef VM_TARGET_PI
    adr x15,.Lpi_secondary
    b .Lpi_el1
.Lpi_secondary:
#endif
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
#ifdef VM_TARGET_PI
.Lpi_el1:
    mrs x0,CurrentEL
    cmp x0,#4
    b.eq .Lpi_entered
    cmp x0,#8
    b.ne halt
    mov x0,#(1 << 31)
    msr hcr_el2,x0
    mov x0,#3
    msr cnthctl_el2,x0
    msr cntvoff_el2,xzr
    ldr x0,=0x33ff
    msr cptr_el2,x0
    ldr x0,=0x30d00800
    msr sctlr_el1,x0
    mov x0,#0x3c5
    msr spsr_el2,x0
    adr x0,.Lpi_entered
    msr elr_el2,x0
    eret
.Lpi_entered:
    br x15
#endif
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
