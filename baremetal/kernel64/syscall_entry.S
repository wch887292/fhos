/* ============================================================
 * syscall 系统调用入口（x86-64 SYSCALL/SYSRET）
 * ABI：调用号 rax；参数 rdi, rsi, rdx, r10, r8, r9
 *
 * SYSCALL 指令有个必须自己处理的坑：硬件只把 RIP 存进 RCX、
 * RFLAGS 存进 R11，然后跳到 LSTAR，**不会切换栈**。
 * 如果直接在用户栈上压寄存器，等于把内核栈交给用户控制：
 * 用户栈未映射就 #PF，恶意程序还能借此踩内核数据。
 * 因此入口第一件事就是把用户 RSP 存起来、换上内核栈。
 *
 * DF/IF/TF 由 FMASK 在 syscall_init 里屏蔽。
 * ============================================================ */

.code64

.global syscall_entry
.extern syscall_dispatch
.extern g_syscall_kernel_rsp
.extern g_syscall_user_rsp

syscall_entry:
    /* 换栈：先存用户 RSP，再用内核栈 */
    movq %rsp, g_syscall_user_rsp(%rip)
    movq g_syscall_kernel_rsp(%rip), %rsp
    testq %rsp, %rsp
    jnz  1f
    /* 内核栈还没准备好（理论上不会发生），退回用用户栈避免死机 */
    movq g_syscall_user_rsp(%rip), %rsp
1:

    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    push %r11
    push %r10
    push %r9
    push %r8
    push %rsi
    push %rdi
    push %rdx
    push %rcx
    push %rax                    /* 栈顶 = 保存的 rax（返回值回写位） */

    /* 参数映射（这里踩过两次坑，务必按此表写）：
     * 用户 ABI：rdi=a rsi=b rdx=c r10=d r8=e r9=f
     * 内核 ABI：rdi=nr rsi=a rdx=b rcx=c r8=d r9=e
     * rdi 要腾出来装 nr，r8/r9 要被 d/e 覆盖，所以用户参数必须
     * 先暂存到已入栈的 callee-saved 寄存器，再统一回填。
     * 之前漏了 r10（把 d 写成用户 r8），导致 Win32 WriteFile 的
     * (nBytesToWrite, lpNumberOfBytesWritten) 两个参数整体对调。 */
    mov  %rdi, %rbx              /* a */
    mov  %rsi, %rbp              /* b */
    mov  %rdx, %r13              /* c */
    mov  %r10, %r14              /* d */
    mov  %r8,  %r15              /* e */
    movq (%rsp), %rdi            /* nr（栈顶即 push 进去的 rax） */
    mov  %rbx, %rsi              /* 第 2 参 = a */
    mov  %rbp, %rdx              /* 第 3 参 = b */
    mov  %r13, %rcx              /* 第 4 参 = c */
    mov  %r14, %r8               /* 第 5 参 = d */
    mov  %r15, %r9               /* 第 6 参 = e */
    call syscall_dispatch

    mov  %rax, (%rsp)            /* 返回值写回栈上保存的 rax */

    pop  %rax
    pop  %rcx
    pop  %rdx
    pop  %rdi
    pop  %rsi
    pop  %r8
    pop  %r9
    pop  %r10
    pop  %r11
    pop  %r15
    pop  %r14
    pop  %r13
    pop  %r12
    pop  %rbx
    pop  %rbp

    /* 回到用户栈再 SYSRET：rcx=RIP、r11=RFLAGS 已由上面的 pop 恢复 */
    movq g_syscall_user_rsp(%rip), %rsp
    sysretq

