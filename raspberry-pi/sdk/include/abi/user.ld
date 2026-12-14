ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x80000000;
 .text : { *(.text.start) *(.text*) *(.rodata*) } :text
 . = 0x80010000;
 .data : { *(.data*) *(.got*) } :data
 .bss (NOLOAD) : { *(.bss*) *(COMMON) } :data
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(SIZEOF(.text) <= 0x10000, "text exceeds 64 KiB")
 ASSERT(. <= 0x80040000, "native image exceeds 256 KiB")
}
