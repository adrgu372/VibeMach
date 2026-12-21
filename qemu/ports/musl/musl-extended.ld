/* SPDX-License-Identifier: GPL-3.0-only */
ENTRY(_start)
PHDRS {
 headers PT_PHDR PHDRS;
 text PT_LOAD FILEHDR PHDRS FLAGS(5);
 data PT_LOAD FLAGS(6);
 tls PT_TLS FLAGS(4);
 eh PT_GNU_EH_FRAME FLAGS(4);
}
SECTIONS {
 PROVIDE_HIDDEN(__ehdr_start = 0x81000000);
 . = 0x81000000 + SIZEOF_HEADERS;
 .text : { KEEP(*(.text.start)) *(.text*) *(.init) *(.fini) } :text
 .rodata : { *(.rodata*) *(.srodata*) } :text
 .eh_frame_hdr : { *(.eh_frame_hdr) } :text :eh
 .eh_frame : { KEEP(*(.eh_frame)) *(.eh_frame.*) } :text
 .gcc_except_table : { *(.gcc_except_table*) } :text
 . = ALIGN(4096);
 .data : { *(.data*) *(.sdata*) *(.got*) } :data
 .preinit_array : { PROVIDE_HIDDEN(__preinit_array_start = .); KEEP(*(.preinit_array*)) PROVIDE_HIDDEN(__preinit_array_end = .); } :data
 .init_array : { PROVIDE_HIDDEN(__init_array_start = .); KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*))) KEEP(*(.init_array)) PROVIDE_HIDDEN(__init_array_end = .); } :data
 .fini_array : { PROVIDE_HIDDEN(__fini_array_start = .); KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*))) KEEP(*(.fini_array)) PROVIDE_HIDDEN(__fini_array_end = .); } :data
 .tdata : { KEEP(*(.tdata.vibemach_anchor)) *(.tdata*) } :data :tls
 .tbss (NOLOAD) : { *(.tbss*) *(.tcommon) } :data :tls
 . = ADDR(.tbss) + SIZEOF(.tbss);
 .bss (NOLOAD) : { *(.bss*) *(.sbss*) *(COMMON) } :data
 /DISCARD/ : { *(.comment*) *(.note*) *(.gnu.build.attributes*) }
 ASSERT(. <= 0x81c00000, "static image exceeds VibeMach 12 MiB extended user image")
}
