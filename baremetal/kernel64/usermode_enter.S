/* ============================================================
 * ring0 → ring3 入口（Stage1.6：带独立地址空间切换 + 可恢复返回）
 *
 * C 原型：long usermode_run(u64 *pml4, u64 entry, u64 user_rsp);
 *   rdi = 进程 PML4 根物理地址（CR3 要写入的值）
 *   rsi = 用户入口 RIP
 *   rdx = 用户栈顶
 *
 * 返回值：
 *   成功进入 ring3 后不返回；
 *   用户态触发异常时由 idt.c 调用 kuser_abort_user()，
 *   恢复内核栈并返回 -1，内核继续运行。
 *
 * iretq 帧顺序（从低到高）：RIP, CS, RFLAGS, RSP, SS
 * 段选择子按 GDT：CS=0x20|3=0x23，DS/SS=0x18|3=0x1B
 * ============================================================ */

.code64

.data
.align 8
.global kuser_saved_rsp
kuser_saved_rsp:
    .quad 0

.text

.global usermode_run
usermode_run:
    /* 记住内核栈，用户态异常时从这里恢复 */
    movq   %rsp, kuser_saved_rsp(%rip)

    /* 切到进程自己的地址空间 */
    movq   %rdi, %cr3

    /* 构造 iretq 帧 */
    pushq  $0x1B                /* SS = 用户数据段 | RPL3 */
    pushq  %rdx                 /* 用户 RSP */
    pushq  $0x202               /* RFLAGS: IF=1 */
    pushq  $0x23                /* CS = 用户代码段 | RPL3 */
    pushq  %rsi                 /* 入口 RIP */

    /* 数据段切到用户段 */
    movw   $0x1B, %ax
    movw   %ax, %ds
    movw   %ax, %es
    movw   %ax, %fs
    movw   %ax, %gs

    /* 恢复 GS base：movw   %gs 会把 base 清成 GDT 里的 0，MSR 才是真正生效值 */
    movq g_user_gs_base(%rip), %rax
    movq %rax, %rdx
    shrq $32, %rdx
    movl $0xC0000101, %ecx
    wrmsr

    /* 清通用寄存器，不把内核数据泄漏给用户态 */
    xorq   %rax, %rax
    xorq   %rbx, %rbx
    xorq   %rcx, %rcx
    xorq   %rdx, %rdx
    xorq   %rsi, %rsi
    xorq   %rdi, %rdi
    xorq   %rbp, %rbp
    xorq   %r8,  %r8
    xorq   %r9,  %r9
    xorq   %r10, %r10
    xorq   %r11, %r11
    xorq   %r12, %r12
    xorq   %r13, %r13
    xorq   %r14, %r14
    xorq   %r15, %r15

    iretq

/* ------------------------------------------------------------
 * 用户态异常终止：丢弃当前（ISR）栈，恢复 usermode_run 的内核栈，
 * 以 -1 返回到 C 调用点。
 * 由 idt.c 在 (cs & 3) == 3 的异常分支里调用，调用后不返回。
 * ------------------------------------------------------------ */
.global kuser_abort_user
kuser_abort_user:
    movq   kuser_saved_rsp(%rip), %rsp
    movq   $-1, %rax
    ret
