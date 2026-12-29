ENTRY(_start64)
SECTIONS
{
    . = 0x1C000;
    _kernel64_start = .;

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

    _kernel64_end = .;

    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.note*)
    }
}