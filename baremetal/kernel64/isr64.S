/* ============================================================
 * 64 位中断桩：32 个异常 + 16 个 IRQ，统一进 interrupt_handler
 * 压栈布局见 kernel64/idt.c 的 struct regs
 * ============================================================ */

.code64

.macro ISR_NOERR num
.globl isr\num
isr\num:
    cli
    pushq $0
    pushq $\num
    jmp isr_common
.endm

.macro ISR_ERR num
.globl isr\num
isr\num:
    cli
    pushq $\num
    jmp isr_common
.endm

.macro IRQ num, vec
.globl irq\num
irq\num:
    cli
    pushq $0
    pushq $\vec
    jmp isr_common
.endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_NOERR 30
ISR_NOERR 31

IRQ 0,  32
IRQ 1,  33
IRQ 2,  34
IRQ 3,  35
IRQ 4,  36
IRQ 5,  37
IRQ 6,  38
IRQ 7,  39
IRQ 8,  40
IRQ 9,  41
IRQ 10, 42
IRQ 11, 43
IRQ 12, 44
IRQ 13, 45
IRQ 14, 46
IRQ 15, 47

/* 系统调用门（int 0x80）：DPL=3，ring3 可直接触发 */
.globl isr128
isr128:
    cli
    pushq $0
    pushq $128
    jmp isr_common

.globl isr_common
isr_common:
    /* 通用寄存器（顺序对应 struct regs 的后半段） */
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rsp
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    /* 内核数据段 */
    movw   $0x10, %ax
    movw   %ax, %ds
    movw   %ax, %es
    movw   %ax, %fs
    movw   %ax, %gs

    movq   %rsp, %rdi
    call   interrupt_handler

    /* 若要返回 ring3，必须把数据段恢复成用户段。
     * iretq 只恢复 CS/SS/RFLAGS/RSP/RIP，不会恢复 DS/ES/FS/GS；
     * 带着 DPL0 的数据段回到 ring3，第一次访问数据就 #GP。
     * 此处 rsp 指向 r15，CS 在 rsp+152（16*8 + int_no + err + rip）。 */
    movq   152(%rsp), %rax
    testq  $3, %rax
    jz     2f
    movw   $0x1B, %ax
    movw   %ax, %ds
    movw   %ax, %es
    movw   %ax, %fs
    movw   %ax, %gs
2:

    popq   %r15
    popq   %r14
    popq   %r13
    popq   %r12
    popq   %r11
    popq   %r10
    popq   %r9
    popq   %r8
    popq   %rdi
    popq   %rsi
    popq   %rbp
    addq   $8, %rsp           /* 跳过保存的 rsp：直接 pop 会覆盖栈指针 */
    popq   %rbx
    popq   %rdx
    popq   %rcx
    popq   %rax

    addq   $16, %rsp          /* 丢弃 int_no 与 err_code */
    iretq