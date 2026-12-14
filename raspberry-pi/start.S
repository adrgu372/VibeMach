/* Pi Zero 2 W firmware entry at 0x80000. Diagnostic, not the QEMU kernel. */
.section .text.boot,"ax"
.global _start
_start:
    msr daifset,#15
    mrs x0,mpidr_el1
    and x0,x0,#3
    cbnz x0,park
    msr spsel,#1
    ldr x1,=__stack_top
    mov sp,x1
    mrs x0,CurrentEL
    cmp x0,#8
    b.ne 1f
    ldr x0,=vectors
    msr vbar_el2,x0
    b 2f
1:  mrs x0,CurrentEL
    cmp x0,#4
    b.ne park
    ldr x0,=vectors
    msr vbar_el1,x0
2:  isb
    ldr x0,=__bss_start
    ldr x1,=__bss_end
3:  cmp x0,x1
    b.hs 4f
    stp xzr,xzr,[x0],#16
    b 3b
4:  dsb sy
    bl pi_main
park:
    wfe
    b park
/* Each vector records its slot then enters a non-returning fault reporter. */
.balign 2048
vectors:
.set slot,0
.rept 16
    mov x0,#slot
    b fault_entry
    .balign 128
    .set slot,slot+1
.endr
fault_entry:
    msr daifset,#15
    mrs x4,CurrentEL
    cmp x4,#8
    b.ne 5f
    mrs x1,esr_el2
    mrs x2,elr_el2
    mrs x3,far_el2
    b 6f
5:  mrs x1,esr_el1
    mrs x2,elr_el1
    mrs x3,far_el1
6:  ldr x5,=__stack_top
    mov sp,x5
    bl pi_fault
    b park
