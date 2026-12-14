ENTRY(_start)
SECTIONS {
 . = 0x40080000;
 .text : { KEEP(*(.text.boot)) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) *(.got*) }
 . = ALIGN(16);
 __bss_start = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(16); }
 __bss_end = .;
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(__bss_end < 0x48000000, "SMP kernel exceeds minimum QEMU RAM")
}
