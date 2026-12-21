/* SPDX-License-Identifier: GPL-3.0-only */
.section .text.start,"ax"
.global _start
.type _start,%function
_start:
    mov x0,sp
    mov x29,xzr
    mov x30,xzr
    b vm_musl_start

.section .tdata.vibemach_anchor,"awT",%progbits
.balign 8
.quad 1
