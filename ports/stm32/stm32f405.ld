/* 1 MB of flash: the firmware, from 384 KB on the table of the board, and from
 * 512 KB on the application, and in the last 256 KB what programs save.
 * CCM is the 64 KB that only the processor can reach. The stack is at the
 * bottom, so that if it overflows that is a fault, not a riddle. */
ENTRY(Reset_Handler)
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 384K
    CCM   (rw)  : ORIGIN = 0x10000000, LENGTH = 64K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}
STACK_SIZE = 28K;

SECTIONS
{
    .text : ALIGN(4) {
        KEEP(*(.vectors))
        *(.text .text.* .rodata .rodata.*)
        . = ALIGN(4);
    } > FLASH
    .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; } > FLASH
    .stack (NOLOAD) : { stack_bottom = .; . += STACK_SIZE; stack_top = .; } > CCM
    fast_start = .;
    fast_end = ORIGIN(CCM) + LENGTH(CCM);
    .noinit (NOLOAD) : { *(.noinit) . = ALIGN(4); } > RAM
    .data : ALIGN(4) { data_start = .; *(.data .data.*) . = ALIGN(4); data_end = .; } > RAM AT > FLASH
    data_flash = LOADADDR(.data);
    .bss (NOLOAD) : ALIGN(4) { bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(8); bss_end = .; } > RAM
    slow_start = .;
    slow_end = ORIGIN(RAM) + LENGTH(RAM);
    /DISCARD/ : { *(.ARM.attributes) *(.comment) *(.init) *(.fini) }
}
