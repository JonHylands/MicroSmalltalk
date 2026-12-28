/* 2 MB of flash: the firmware; from 512 KB on the table of the board; from 1 MB
 * on the application, 512 KB; the last 512 KB are for what programs save. The two
 * small banks of RAM follow the large one, so it is all one piece. The stack is at
 * the bottom, so that if it overflows that is a fault, not a riddle. */
ENTRY(Reset_Handler)
MEMORY
{
    FLASH (rx)  : ORIGIN = 0x10000000, LENGTH = 512K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 264K
}
STACK_SIZE = 28K;

SECTIONS
{
    .boot2 : { KEEP(*(.boot2)) } > FLASH
    ASSERT(SIZEOF(.boot2) == 256, "the second bootloader has to be 256 bytes")
    .vectors : { KEEP(*(.vectors)) } > FLASH
    .stack (NOLOAD) : { stack_bottom = .; . += STACK_SIZE; stack_top = .; } > RAM
    /* Before .text, which takes all that is left: the interpreter runs from RAM. */
    .data : ALIGN(4) {
        data_start = .;
        *interp.o(.text .text.*)
        *(.time_critical*)
        *(.data .data.*)
        . = ALIGN(4);
        data_end = .;
    } > RAM AT > FLASH
    data_flash = LOADADDR(.data);
    .text : ALIGN(4) { *(.text .text.* .rodata .rodata.* .flashdata*) . = ALIGN(4); } > FLASH
    .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; } > FLASH
    .bss (NOLOAD) : ALIGN(4) { bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(8); bss_end = .; } > RAM
    memory_start = .;
    memory_end = ORIGIN(RAM) + LENGTH(RAM);
    /DISCARD/ : { *(.ARM.attributes) *(.comment) *(.init) *(.fini) }
}
