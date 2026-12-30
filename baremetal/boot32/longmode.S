/* ============================================================
 * 长模式切换：开 PAE -> 装 PML4 -> EFER.LME -> 开分页 -> 远跳 64 位
 * 由 paging.c 调用。跳过去之后不再返回。
 * ============================================================ */

.code32
.section .text
.globl longmode_launch

longmode_launch:
    pushl   %ebp
    movl    %esp, %ebp
    movl    8(%ebp), %ecx            /* PML4 物理地址 */

    /* CR4：PAE(5) + OSFXSR(9) + OSXMMEXCPT(10)
     * SSE 指令（movq %rax,%xmm 之类）在 OSFXSR=0 时会直接 #UD，
     * 而 mingw 编译的浮点代码一定会用 SSE2 —— 必须在进 64 位前打开。 */
    movl    %cr4, %eax
    orl     $((1 << 5) | (1 << 9) | (1 << 10)), %eax
    movl    %eax, %cr4

    /* CR0：EM=0、TS=0、MP=1（否则 SSE 指令同样 #UD / #NM） */
    movl    %cr0, %eax
    andl    $(~( (1 << 2) | (1 << 3) )), %eax
    orl     $(1 << 1), %eax
    movl    %eax, %cr0

    /* CR3 = PML4 */
    movl    %ecx, %cr3

    /* EFER.LME = 1（MSR 0xC0000080） */
    movl    $0xC0000080, %ecx
    rdmsr
    orl     $(1 << 8), %eax
    wrmsr

    /* CR0.PG = 1（保持 PE=1） */
    movl    %cr0, %eax
    orl     $(1u << 31), %eax
    movl    %eax, %cr0

    lgdt    gdt64_desc

    /* 远跳 64 位内核入口（固定物理 0x1C000，1MB 内实模式可达） */
    ljmp    $0x08, $0x1C000

1:
    cli
    hlt
    jmp     1b

/* ================= 64 位 GDT ================= */
.align 8
gdt64:
    .quad 0x0000000000000000        /* 0x00 null */
    .quad 0x00AF9A000000FFFF        /* 0x08 64-bit code */
    .quad 0x00CF92000000FFFF        /* 0x10 64-bit data */
gdt64_end:

gdt64_desc:
    .word gdt64_end - gdt64 - 1
    .long gdt64