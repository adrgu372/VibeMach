.section .text.start,"ax"
.global _start
.type _start,%function
_start:
    ldr x0,[sp]
    add x1,sp,#8
    add x2,x1,x0,lsl #3
    add x2,x2,#8
    adrp x3,vibe_environ
    add x3,x3,:lo12:vibe_environ
    str x2,[x3]
    bl main
    bl vibe_exit
1:  b 1b
.size _start,.-_start
