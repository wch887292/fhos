ENTRY(_start32)
SECTIONS
{
    . = 0x10000;
    _boot32_start = .;

    .text : ALIGN(16) { *(.text*) }
    .rodata : ALIGN(16) { *(.rodata*) }
    .data : ALIGN(16) { *(.data*) }

    .bss : ALIGN(16) {
        _bss_start = .;
        *(COMMON)
        *(.bss*)
        . = ALIGN(16);
        _bss_end = .;
    }

    _boot32_end = .;

    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.note*)
    }
}