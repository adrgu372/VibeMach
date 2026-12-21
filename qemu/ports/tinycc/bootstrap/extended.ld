/* SPDX-License-Identifier: GPL-3.0-only */
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x81000000;
 .text : { *(.text.start) *(.text*) *(.rodata*) } :text
 . = ALIGN(4096);
 .data : { *(.data*) *(.got*) } :data
 .bss (NOLOAD) : { *(.bss*) *(COMMON) } :data
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(. <= 0x81c00000,"extended image overflow")
}
