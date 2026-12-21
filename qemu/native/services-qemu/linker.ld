ENTRY(_start)
PROVIDE(__kernel_base = 0x40080000);
SECTIONS {
 . = __kernel_base;
 .text : { KEEP(*(.text.boot)) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) *(.got*) }
 . = ALIGN(16);
 __bss_start = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(16); }
 __bss_end = .;
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(__bss_end - __kernel_base < 0x07800000, "SMP kernel exceeds minimum target RAM")
}
