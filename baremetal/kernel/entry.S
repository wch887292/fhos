/* Fhzfhos 内核入口：清 BSS -> 调 kmain */

.code32
.section .text
.globl _kernel_entry
.extern kmain
.extern _bss_start
.extern _bss_end

_kernel_entry:
    cli
    movl    4(%esp), %eax          /* e820 信息块指针 */

    /* 先清 BSS，再传参 */
    pushl   %eax
    movl    $_bss_start, %edi
    movl    $_bss_end, %ecx
    subl    %edi, %ecx
    xorl    %eax, %eax
    rep     stosb
    popl    %eax

    movl    $0x70000, %esp
    pushl   %eax
    call    kmain

1:
    cli
    hlt
    jmp     1b