/* ============================================================
 * Fhzfhos ring3 用户程序（Stage1.7：并发 + 调度验证版）
 *
 * 链接基址 0x0000008000000000（PML4[1] 用户槽），全部 RIP 相对寻址。
 * 内核在用户栈顶前一格写入 mode：
 *   mode = 0  跑 3 轮「打印 + syscall yield」，然后 syscall 退出
 *   mode = 1  跑完 3 轮后读内核代码页 0x1C000，必须 #PF 被杀
 *
 * 系统调用走 int 0x80：rax = 号，rdi/rsi/rdx = 参数
 *   2 = YIELD（让出 CPU，调度器换到别的进程，同时换 CR3）
 *   3 = THREAD_EXIT
 *   6 = LOG（rdi = 用户态字符串地址）
 * ============================================================ */

.code64

.global _start
_start:
    movq (%rsp), %r12           /* mode（内核放在栈顶前一格） */
    movq $3, %r13               /* 3 轮 */

1:  movq $6, %rax               /* LOG */
    leaq msg_round(%rip), %rdi
    int  $0x80

2:  movq $2, %rax               /* YIELD：必须能从别的进程切回来 */
    int  $0x80

    decq %r13
    jnz  1b

    testq %r12, %r12
    jz   3f                      /* mode==0：干净退出 */

    /* ---- 越权探针（mode==1）---- */
    movq $6, %rax
    leaq msg_probe(%rip), %rdi
    int  $0x80

    movq 0x1C000, %rbx          /* 内核代码页 US=0，ring3 读必 #PF */

    movq $6, %rax
    leaq msg_leak(%rip), %rdi
    int  $0x80

4:  jmp 4b

    /* ---- 正常退出 ---- */
3:  movq $6, %rax
    leaq msg_done(%rip), %rdi
    int  $0x80

    movq $3, %rax               /* THREAD_EXIT */
    int  $0x80

5:  jmp 5b

msg_round:
    .asciz "  [ring3] tick (yield to scheduler)\n"
msg_probe:
    .asciz "  [ring3] probe kernel page 0x1C000 (expect #PF, this process dies)\n"
msg_leak:
    .asciz "  [ring3] BUG: kernel memory readable from ring3!\n"
msg_done:
    .asciz "  [ring3] done, exiting via syscall\n"
