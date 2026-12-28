/* The second bootloader, which can run anywhere. */
SECTIONS { . = 0; .text : { *(.text) } /DISCARD/ : { *(.ARM.attributes) } }
