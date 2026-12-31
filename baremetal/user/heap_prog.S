/* ============================================================
 * Fhzfhos 用户态堆压力程序（Stage1.8.2：按需分页）
 *
 * 运行方式：控制台 `heap`
 *
 * 用 SYS_HEAP_BASE(7) / SYS_HEAP_LIMIT(8) 问内核要堆边界，
 * 然后对整段堆按 4KB 步长逐页写、逐页回读校验。
 * 内核在这之前没给它映射任何堆页 —— 每一页都是 #PF 现场补的。
 *
 * 更早的 2MB 大页模型下，这段代码连第一页都摸不到就直接被杀。
 * ============================================================ */

.code64

.global _start
_start:
    /* 1) 问堆边界 */
    movq $7, %rax               /* SYS_HEAP_BASE */
    int  $0x80
    movq %rax, %rbx             /* rbx = base */

    movq $8, %rax               /* SYS_HEAP_LIMIT */
    int  $0x80
    subq %rbx, %rax
    shrq $12, %rax
    movq %rax, %r14             /* r14 = 页数 */

    movq $6, %rax
    leaq msg_begin(%rip), %rdi
    int  $0x80

    /* 2) 逐页写：每页首 dword 写哨兵，页内 +8 写页号（防页内错位） */
    xorq %rcx, %rcx
1:  movq %rcx, %rax
    shlq $12, %rax
    addq %rbx, %rax
    movl $0xA5A5A5A5, (%rax)
    movl %ecx, 8(%rax)
    incq %rcx
    cmpq %r14, %rcx
    jb   1b

    /* 3) 逐页回读校验 */
    xorq %rcx, %rcx
2:  movq %rcx, %rax
    shlq $12, %rax
    addq %rbx, %rax
    cmpl $0xA5A5A5A5, (%rax)
    jne  9f
    cmpl %ecx, 8(%rax)
    jne  9f
    incq %rcx
    cmpq %r14, %rcx
    jb   2b

    movq $6, %rax
    leaq msg_ok(%rip), %rdi
    int  $0x80
    jmp  8f

9:  movq $6, %rax
    leaq msg_bad(%rip), %rdi
    int  $0x80

8:  movq $3, %rax               /* SYS_THREAD_EXIT */
    int  $0x80
7:  jmp  7b

msg_begin:
    .asciz "  [ring3] heap: walking whole heap, one 4KB page at a time\n"
msg_ok:
    .asciz "  [ring3] heap: 8MB write+readback OK\n"
msg_bad:
    .asciz "  [ring3] heap: MISMATCH\n"
