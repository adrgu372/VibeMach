/* Same static ELF ABI as Native 0.2: x0 mode, x1 PID, x2 peer. */
.section .text.start,"ax"
.global _start
_start:
    mov x20,x1
    mov x21,x2
    cmp x0,#1
    b.eq receiver
    cmp x0,#2
    b.eq sender
    cmp x0,#3
    b.eq kernel_fault
    cmp x0,#4
    b.eq guard_fault
    cmp x0,#5
    b.eq rx_fault
    cmp x0,#6
    b.eq timeout
    cmp x0,#7
    b.eq shared_a
    cmp x0,#8
    b.eq shared_b
    cmp x0,#9
    b.eq vm_pair_a
    cmp x0,#10
    b.eq vm_pair_b
    cmp x0,#11
    b.eq vm_ro
    cmp x0,#12
    b.eq vm_unmap
    cmp x0,#13
    b.eq life_parent
    cmp x0,#14
    b.eq life_spawn
    cmp x0,#15
    b.eq life_exec
    cmp x0,#16
    b.eq life_thread
    /* No syscall, no cooperative yield until kernel asks us to exit. */
    adrp x22,private
    add x22,x22,:lo12:private
    str x20,[x22]
    msr tpidr_el0,x20
    mov x19,#0
    movi v0.2d,#0
spin:
    add x19,x19,#1
    dup v0.2d,x19
    ldr x0,[x22,#8]
    cbz x0,spin
    umov x0,v0.d[0]
    cmp x0,x19
    b.ne fail
    umov x0,v0.d[1]
    cmp x0,x19
    b.ne fail
    mrs x0,tpidr_el0
    cmp x0,x20
    b.ne fail
    ldr x0,[x22]
    cmp x0,x20
    b.ne fail
    b vm_stress
/* Eight CPU-bound workers each reserve 8 anonymous pages, demand-fault them,
 * check zero-fill and isolation, then unmap half; exit reclaims the rest. */
vm_stress:
    ldr x25,=0x80040000
    mov x0,x25
    mov x1,#32768
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cmn x0,#17
    b.ne fail
    mov x26,#0
1:  ldr x0,[x25,x26]
    cbnz x0,fail
    str x20,[x25,x26]
    add x26,x26,#4096
    cmp x26,#32768
    b.ne 1b
    mov x26,#0
2:  ldr x0,[x25,x26]
    cmp x0,x20
    b.ne fail
    add x26,x26,#4096
    cmp x26,#32768
    b.ne 2b
    mov x0,x25
    mov x1,#16384
    mov x8,#21
    svc #0
    cbnz x0,fail
    b good
receiver:
    mov x0,#1
    mov x1,#0
    mov x8,#4
    svc #0
    cmn x0,#13
    b.ne fail
    mov x0,#100
    mov x1,#1
    mov x8,#5
    svc #0
    cbnz x0,fail
    cmp x1,x21
    b.ne fail
    mov x3,#0x1234
    cmp x2,x3
    b.ne fail
    b good
sender:
    mov x0,#2
    mov x1,#0
    mov x8,#4
    svc #0
    cmn x0,#13
    b.ne fail
    mov x0,#0
    mov x1,#1
    mov x8,#5
    svc #0
    cmn x0,#13
    b.ne fail
    mov x0,#1
    mov x1,#0x1234
    mov x8,#4
    svc #0
    cbnz x0,fail
    b good
kernel_fault:
    mov x0,#0x40000000
    ldr x1,[x0]
    b fail
guard_fault:
    ldr x0,=0x801fb000
    ldr x1,[x0]
    b fail
rx_fault:
    adr x0,_start
    str xzr,[x0]
    b fail
timeout:
    mov x0,#3
    mov x1,#2
    mov x8,#5
    svc #0
    cmn x0,#110
    b.ne fail
    b good                     /* timeout passed; never enter shared test */
/* Shared task: separate stack/TLS, shared RW data. Kernel test flags make
 * the contended mutex and blocked semaphore paths deterministic. */
shared_a:
    mov x24,#1
    b shared_start
shared_b:
    mov x24,#2
shared_start:
    sub sp,sp,#16
    str x20,[sp]
    msr tpidr_el0,x20
    mov x8,#2
    svc #0
    cmp x0,#15
    b.ne fail
    mov x8,#8
    svc #0
    cmp x0,x20
    b.ne fail
    adrp x22,shared_counter
    add x22,x22,:lo12:shared_counter
    add x23,x22,#8
    mov x8,#10
    svc #0
    cbnz x0,fail
    cmp x24,#2
    b.eq shared_increment
1:  ldar x0,[x23]
    tbz x0,#0,1b
shared_increment:
    ldr x0,[x22]
    add x0,x0,#1
    str x0,[x22]
    mov x8,#11
    svc #0
    cbnz x0,fail
    cmp x24,#2
    b.eq shared_signal
    mov x8,#12
    svc #0
    cbnz x0,fail
    b shared_check
shared_signal:
2:  ldar x0,[x23]
    tbz x0,#1,2b
    mov x8,#13
    svc #0
    cbnz x0,fail
shared_check:
    ldr x0,[sp]
    cmp x0,x20
    b.ne fail
    mrs x0,tpidr_el0
    cmp x0,x20
    b.ne fail
    ldr x0,[x22]
    cmp x0,#2
    b.ne fail
    add sp,sp,#16
    /* Both threads share this naturally aligned private futex word. */
    add x27,x23,#8
    cmp x24,#2
    b.eq futex_waker
    mov x0,x27
    mov x1,#0
    mov x2,#300
    mov x8,#74
    svc #0
    cbnz x0,fail
    mov x0,x27
    mov x1,#1
    mov x2,#2
    mov x8,#74
    svc #0
    cmn x0,#11
    b.ne fail
    mov x0,x27
    mov x1,#0
    mov x2,#2
    mov x8,#74
    svc #0
    cmn x0,#110
    b.ne fail
    b futex_done
futex_waker:
    mov x26,#300
1:  mov x0,x27
    mov x1,#1
    mov x8,#75
    svc #0
    cmp x0,#1
    b.eq futex_done
    cbnz x0,fail
    subs x26,x26,#1
    b.eq fail
    mov x0,#1
    mov x8,#6
    svc #0
    b 1b
futex_done:
    /* Sibling threads on CPU0/1 exercise live page-table changes. The
     * reader warms its translation and polls a separate ELF data page
     * while its peer unmaps and recreates the virtual address. */
    ldr x25,=0x80040000
    cmp x24,#2
    b.eq remap_reader
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x0,#0x111
    str x0,[x25]
    mov x0,#7
    stlr x0,[x23]
1:  ldar x0,[x23]
    tbz x0,#3,1b
    mov x0,x25
    mov x1,#4096
    mov x8,#21
    svc #0
    cbnz x0,fail
    add x0,x25,#4096
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x0,#0x222
    str x0,[x25,#4096]
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x0,#0x333
    str x0,[x25]
    mov x0,#31
    stlr x0,[x23]
    b good
remap_reader:
2:  ldar x0,[x23]
    tbz x0,#2,2b
    ldr x0,[x25]
    cmp x0,#0x111
    b.ne fail
    mov x0,#15
    stlr x0,[x23]
3:  ldar x0,[x23]
    tbz x0,#4,3b
    ldr x0,[x25]
    cmp x0,#0x333
    b.ne fail
    mov x0,#63
    stlr x0,[x23]
    b good
/* Two different tasks on CPU2/3: common writable frame and a COW frame. */
vm_pair_a:
    mov x24,#1
    b vm_pair
vm_pair_b:
    mov x24,#2
vm_pair:
    ldr x25,=0x80040000
    add x26,x25,#4096
    ldr x0,[x26]
    mov x3,#0x1234
    cmp x0,x3
    b.ne fail
    str x24,[x26]
    cmp x24,#1
    b.eq 1f
    add x27,x25,#8
    mov x28,x25
    b 2f
1:  mov x27,x25
    add x28,x25,#8
2:  stlr x24,[x27]
3:  ldar x0,[x28]
    cbz x0,3b
    cmp x0,x24
    b.eq fail
    ldr x0,[x26]
    cmp x0,x24
    b.ne fail
    b good
vm_ro:
    ldr x25,=0x80040000
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    str x20,[x25]
    mov x0,x25
    mov x1,#4096
    mov x2,#4
    mov x8,#22
    svc #0
    cbnz x0,fail
    ldr x0,[x25]
    cmp x0,x20
    b.ne fail
    str xzr,[x25]              /* expected permission fault */
    b fail
vm_unmap:
    ldr x25,=0x80040000
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    str x20,[x25]
    mov x0,x25
    mov x1,#4096
    mov x8,#21
    svc #0
    cbnz x0,fail
    ldr x0,[x25]               /* expected translation fault */
    b fail
/* Dynamic phase. Four pinned supervisors each run eight cycles, checking
 * fresh ELF, sibling memory, stack/TLS clone, COW and stale handles. */
life_parent:
    mov x24,#8
    adrp x22,shared_counter
    add x22,x22,:lo12:shared_counter
    ldr x25,=0x80040000
life_round:
    mov x8,#30
    svc #0
    cmp x0,#0
    b.le fail
    mov x23,x0
    mov x8,#32
    svc #0
    cmp x0,#42
    b.ne fail
    mov x0,x23
    mov x8,#32
    svc #0
    cmn x0,#3
    b.ne fail
    str xzr,[x22]
    mov x8,#31
    svc #0
    cmp x0,#0
    b.le fail
    mov x23,x0
    mov x8,#33
    svc #0
    cmp x0,#43
    b.ne fail
    ldr x0,[x22]
    cmp x0,#0x345
    b.ne fail
    mov x0,x23
    mov x8,#33
    svc #0
    cmn x0,#3
    b.ne fail
    mov x0,x25
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x26,#0x123
    str x26,[x25]
    str x26,[x22]
    msr tpidr_el0,x26
    sub sp,sp,#16
    str x26,[sp]
    mov x8,#34
    svc #0
    cbz x0,life_fork_child
    cmp x0,#0
    b.lt fail
    mov x23,x0
    mov x8,#32
    svc #0
    cmp x0,#44
    b.ne fail
    ldr x0,[x25]
    cmp x0,x26
    b.ne fail
    ldr x0,[x22]
    cmp x0,x26
    b.ne fail
    ldr x0,[sp]
    cmp x0,x26
    b.ne fail
    add sp,sp,#16
    mov x0,x23
    mov x8,#32
    svc #0
    cmn x0,#3
    b.ne fail
    mov x0,x25
    mov x1,#4096
    mov x8,#21
    svc #0
    cbnz x0,fail
    subs x24,x24,#1
    b.ne life_round
    b good
life_fork_child:
    ldr x0,[x25]
    cmp x0,x26
    b.ne fail
    ldr x0,[x22]
    cmp x0,x26
    b.ne fail
    ldr x0,[sp]
    cmp x0,x26
    b.ne fail
    mrs x0,tpidr_el0
    cmp x0,x26
    b.ne fail
    mov x0,#0x456
    str x0,[x25]
    str x0,[x22]
    str x0,[sp]
    ldr x1,[x25]
    cmp x0,x1
    b.ne fail
    mov x0,#44
    b done
life_spawn:
    adrp x22,shared_counter
    add x22,x22,:lo12:shared_counter
    ldr x0,[x22]
    cbnz x0,fail
    mov x0,#0x789
    str x0,[x22]
    /* Reserve a lazy mapping. Exec must remove it. */
    ldr x0,=0x80040000
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x8,#35
    svc #0
    b fail                     /* successful exec never returns here */
life_exec:
    adrp x22,shared_counter
    add x22,x22,:lo12:shared_counter
    ldr x0,[x22]
    cbnz x0,fail
    mrs x0,tpidr_el0
    cbnz x0,fail
    ldr x0,=0x80040000
    mov x1,#4096
    mov x2,#6
    mov x8,#20
    svc #0
    cbnz x0,fail
    mov x0,#42
    b done
life_thread:
    adrp x22,shared_counter
    add x22,x22,:lo12:shared_counter
    ldr x0,[x22]
    cbnz x0,fail
    sub sp,sp,#16
    mov x0,#0x345
    str x0,[sp]
    str x0,[x22]
    msr tpidr_el0,x0
    mov x8,#3
    svc #0
    ldr x0,[sp]
    cmp x0,#0x345
    b.ne fail
    mrs x0,tpidr_el0
    cmp x0,#0x345
    b.ne fail
    mov x0,#43
    b done
good:
    mov x0,#0
    b done
fail:
    mov x0,#1
done:
    mov x8,#0
    svc #0
    b .
.section .data,"aw"
.balign 8
private: .quad 0,0

shared_counter: .quad 0
shared_flags: .quad 0
shared_futex: .quad 0
