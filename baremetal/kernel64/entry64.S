/* ============================================================
 * FhOS kernel64 入口（64 位长模式）
 * 由 boot32 远跳进入，物理加载位置 0x1C000
 * ============================================================ */

.code64
.section .text
.globl _start64

.extern kmain64
.extern _bss_start
.extern _bss_end

_start64:
    cli

    /* 数据段选择子（boot32 GDT 中的 0x10） */
    movw    $0x10, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %fs
    movw    %ax, %gs
    movw    %ax, %ss

    /* 清 BSS */
    movq    $_bss_start, %rdi
    movq    $_bss_end, %rcx
    subq    %rdi, %rcx
    xorq    %rax, %rax
    rep     stosb

    /* 内核栈（镜像预留区之外，0x5D000） */
    movq    $0x5D000, %rsp
    movq    %rsp, %rbp

    call    kmain64

1:
    cli
    hlt
    jmp     1b