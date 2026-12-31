/* ============================================================
 * PE32+ 测试程序（Stage1.7：Stage2 PE 加载器验证）
 *
 * 这不是 Fhzfhos 的自定义格式，而是按 Microsoft PE/COFF 规范打包的
 * 64 位 Windows 可执行映像：DOS 头 + "PE\0\0" + COFF 头 +
 * PE32+ 可选头 + 节表 + .text 节。Fhzfhos 的 PE 加载器解析它、
 * 按节表把节摆到 ImageBase+VirtualAddress，然后跳进 IMP 位 = 3 执行。
 *
 * 它只依赖 int 0x80（Fhzfhos 的 syscall 门），不调用任何 Windows API，
 * 所以能在这里跑通的是"PE 映像装载 + 执行"这条链路本身。
 * ============================================================ */

.code64
.global _start
_start:
    movq $6, %rax                    /* SYS_LOG */
    leaq msg_hello(%rip), %rdi
    int  $0x80

    movq $1, %rax                    /* SYS_GET_PID */
    int  $0x80

    movq $6, %rax
    leaq msg_ok(%rip), %rdi
    int  $0x80

    movq $3, %rax                    /* SYS_THREAD_EXIT */
    int  $0x80

1:  jmp 1b

msg_hello:
    .asciz "  [PE] PE32+ image loaded from FAT32 and entered at ring3\n"
msg_ok:
    .asciz "  [PE] syscalls work from PE section memory, exiting\n"
