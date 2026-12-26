ENTRY(_start)
PROVIDE(__kernel_base = 0x40080000);
PHDRS { code PT_LOAD FLAGS(5); ram PT_LOAD FLAGS(6); }
SECTIONS {
 . = __kernel_base;
 .text : { KEEP(*(.text.boot)) *(.text*) } :code
 .rodata : { *(.rodata*) }
 . = ALIGN(4096);
 .data : { *(.data*) *(.got*) } :ram
 . = ALIGN(16);
 __bss_start = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(16); } :ram
 __bss_end = .;
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(__bss_end - __kernel_base < 0x07800000, "SMP kernel exceeds minimum target RAM")
}
