/* SPDX-License-Identifier: GPL-3.0-only */
ENTRY(_start)
PHDRS {
 headers PT_PHDR PHDRS;
 text PT_LOAD FILEHDR PHDRS FLAGS(5);
 data PT_LOAD FLAGS(6);
 tls PT_TLS FLAGS(4);
}
SECTIONS {
 . = 0x80000000 + SIZEOF_HEADERS;
 .text : { KEEP(*(.text.start)) *(.text*) *(.init) *(.fini) } :text
 .rodata : { *(.rodata*) *(.srodata*) } :text
 . = ALIGN(4096);
 .data : { *(.data*) *(.sdata*) *(.got*) } :data
 .init_array : { PROVIDE_HIDDEN(__init_array_start = .); KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) PROVIDE_HIDDEN(__init_array_end = .); } :data
 .fini_array : { PROVIDE_HIDDEN(__fini_array_start = .); KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*))) KEEP(*(.fini_array)) PROVIDE_HIDDEN(__fini_array_end = .); } :data
 .tdata : { *(.tdata*) } :data :tls
 .tbss (NOLOAD) : { *(.tbss*) *(.tcommon) } :data :tls
 . = ADDR(.tbss) + SIZEOF(.tbss);
 .bss (NOLOAD) : { *(.bss*) *(.sbss*) *(COMMON) } :data
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) *(.gnu.build.attributes*) }
 ASSERT(. <= 0x80040000, "static image exceeds VibeMach 256 KiB user image")
}
