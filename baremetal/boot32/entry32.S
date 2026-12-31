/* ============================================================
 * Fhzfhos boot32 入口（32 位保护模式）
 * 清 BSS -> 调 kernel32_main，由其建页表并切长模式
 * 物理加载位置 0x10000，由 Stage2 读入
 * ============================================================ */

.code32
.section .text
.globl _start32

.extern kernel32_main
.extern _bss_start
.extern _bss_end

_start32:
    cli

    /* 清 BSS */
    movl    $_bss_start, %edi
    movl    $_bss_end, %ecx
    subl    %edi, %ecx
    xorl    %eax, %eax
    rep     stosb

    /* 栈兜底（Stage2 已设 0x70000，这里再固定一次） */
    movl    $0x70000, %esp
    movl    %esp, %ebp

    call    kernel32_main

1:
    cli
    hlt
    jmp     1b