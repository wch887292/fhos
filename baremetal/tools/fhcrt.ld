SECTIONS
{
  . = 0x0;
  .fcrt : {
    *(.text*) *(.data*) *(.rdata*) *(.bss*) *(COMMON)
  }
  /DISCARD/ : { *(.reloc) *(.edata) *(.idata) *(.pdata) *(.xdata) *(.debug*) }
}
