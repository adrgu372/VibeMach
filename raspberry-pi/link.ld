ENTRY(_start)
SECTIONS {
 . = 0x80000;
 .text : { __text_start = .; KEEP(*(.text.boot)) *(.text*) *(.rodata*) . = ALIGN(4096); __text_end = .; }
 .data : { *(.data*) *(.got*) }
 . = ALIGN(4096);
 __bss_start = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(16); }
 . = ALIGN(65536);
 .ui_cache (NOLOAD) : { __ui_start = .; *(.ui_cache) . = ALIGN(65536); __ui_end = .; }
 __bss_end = .;
 . = ALIGN(4096);
 .stack (NOLOAD) : { . += 65536; }
 __stack_top = .;
 __image_end = .;
 /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
 ASSERT(__image_end < 0x1000000, "diagnostic memory budget")
}
