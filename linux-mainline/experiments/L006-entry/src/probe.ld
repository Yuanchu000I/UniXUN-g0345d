ENTRY(_start)
SECTIONS {
    . = 0;
    .head : { KEEP(*(.head)) }
    . = 0x8000;
    .text : { KEEP(*(.entry)) *(.text*) }
    .rodata : { *(.rodata*) }
    ASSERT(. < 0x20000, "code overlaps stack")
    .forbidden : { *(.data*) *(.bss*) *(.got*) *(.init*) *(.fini*) }
    ASSERT(SIZEOF(.forbidden) == 0, "unexpected mutable data or GOT")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
