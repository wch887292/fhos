/* ============================================================
 * Fhzfhos kernel64 入口（64 位长模式）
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

    /* 内核栈放进 .bss（Stage1.8.2）：以前写成固定的一个裸地址（在 _kernel64_end 之外），PMM 会当空闲页发出去 —— 页分配一多
     * 就把自己的栈踩了（Stage1.8.2 堆测试 2048 次分配直接踩爆）。
     * 放进 .bss 后栈落在内核保留区内，PMM 自然避开。 */
    movq    $boot_stack_top, %rsp
    movq    %rsp, %rbp

    call    kmain64

1:
    cli
    hlt
    jmp     1b

/* 内核启动栈：12KB，位于 .bss 内，随镜像一起被 PMM 保留 */
.section .bss
.align 16
boot_stack:
    .skip 0x3000
boot_stack_top: