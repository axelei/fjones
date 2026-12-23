/* The loader is a flat binary: entry first, then the rest, its variables included. */
OUTPUT_FORMAT("elf32-powerpc")
SECTIONS
{
    . = 0x81200000;
    .text : { *(.entry) *(.text*) *(.rodata*) *(.data*) *(.sdata*) . = ALIGN(32); *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(32); }
    /DISCARD/ : { *(.eh_frame) *(.comment) *(.gnu.attributes) }
}
