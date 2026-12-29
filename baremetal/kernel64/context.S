/* ============================================================
 * 线程上下文切换（64 位 System V 调用约定）
 * switch_to(prev=rdi, next=rsi)
 * 保存被调用者保存寄存器到 prev 内核栈，恢复 next 上下文后 ret 进入入口
 * ============================================================ */

.code64
.section .text
.globl switch_to

switch_to:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    testq %rdi, %rdi
    jz 1f
    movq %rsp, (%rdi)          /* prev->rsp = 当前栈指针 */
1:
    movq (%rsi), %rsp          /* 恢复 next->rsp */

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret

/* ------------------------------------------------------------
 * 用户线程首次进入 ring3：switch_to 的 ret 落在这里。
 * 此时栈顶正是创建线程时摆好的 iretq 帧（RIP CS RFLAGS RSP SS）。
 * CR3 已由 sched_switch 换成该进程的页表根。
 * ------------------------------------------------------------ */
.globl user_thread_stub
user_thread_stub:
    movw $0x1B, %ax             /* 用户数据段选择子 | RPL3 */
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    /* 恢复 GS base：movw %gs 会把 base 清成 GDT 里的 0，MSR 才是真正生效值 */
    movq g_user_gs_base(%rip), %rax
    movq %rax, %rdx
    shrq $32, %rdx
    movl $0xC0000101, %ecx
    wrmsr
    xorq %rax, %rax
    xorq %rbx, %rbx
    xorq %rcx, %rcx
    xorq %rdx, %rdx
    xorq %rsi, %rsi
    xorq %rdi, %rdi
    xorq %rbp, %rbp
    xorq %r8,  %r8
    xorq %r9,  %r9
    xorq %r10, %r10
    xorq %r11, %r11
    xorq %r12, %r12
    xorq %r13, %r13
    xorq %r14, %r14
    xorq %r15, %r15
    iretq
