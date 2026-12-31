#ifndef FHOS_WIN32_H
#define FHOS_WIN32_H

#include "kernel.h"

/* ============================================================
 * 最小 Win32 ABI 层（Stage1.8.3）
 *
 * 三层分工：
 *   1) 内核：syscall 表里 SYS_W32_*（真正的实现：写控制台、退出、睡眠……）
 *   2) 用户态 stub 页：每个导出符号一小段胶水，把 Windows 调用约定
 *      （rcx/rdx/r8/r9）翻译成 Fhzfhos 调用约定（rdi/rsi/rdx/r10），
 *      然后 syscall，再 ret —— 用户程序看到的仍是"调了个函数"。
 *   3) 装载器：解析 PE 导入表，把 IAT 每一项指向对应的 stub。
 *
 * 这样用户态永远不直接碰 syscall 号，Windows 程序也不需要改一行代码。
 * ============================================================ */

#define WIN32_STUB_VADDR 0x0000008040000000ULL   /* 用户段 PD[32]：栈上方一页 */
#define WIN32_STUB_PAGE  4096u
#define WIN32_STUB_SLOT  32u                     /* 每个符号占 32 字节 */

/* Stage1.8.4：fhcrt（用户态 CRT 支撑库）的固定装载地址。
 * 0x8050000000 落在 PML4[1] 用户槽的 pdpt[1]/pd[40]，和栈(0x803F..)、
 * stub 页(0x8040..) 都不冲突。库里的函数/变量地址 = FHCRT_BASE + 偏移，
 * 所以 IAT 直接填这个地址即可，不需要再翻一次调用约定。 */
/* Stage1.8.4：用户态 TEB / TLS。
 * mingw 的 __tmainCRTStartup 第二条指令就是 `mov %gs:0x30,%rax`（读 TEB.Self），
 * 没有 TEB 它第一步就踩空指针（cr2=0x30）。所以每个 PE 进程都必须有自己的
 * TEB，并在进 ring3 前把 IA32_GS_BASE 指过去。 */
#define USER_TEB_VADDR   0x0000008040200000ULL
#define USER_TLS_VADDR   0x0000008040201000ULL

#define FHCRT_BASE       0x0000008050000000ULL
#define FHCRT_MAX        0x0000000000020000ULL   /* 128KB 窗口，实际用 ~4KB */

/* 建 stub 页 + 解析 image 的导入表并把 IAT 填成 stub 地址。
 * 成功 0；-2..-9 结构性错误；-20..-25 导入表解析/符号未解析。
 * 没有导入表（纯 syscall 的测试 PE）返回 0，不打错误。 */
int win32_patch_imports(u64 *pml4, const u8 *src, u64 file_size);

/* 内核侧读写用户内存（逐页翻译用户地址），成功 0，失败 -1 */
/* 给进程造一页 TEB + 一页 TLS 槽，布局按 x64 NT_TIB；返回 TEB 虚拟地址 */
int win32_setup_teb(u64 *pml4, u32 pid, u32 tid, u64 *out_teb);

void win32_find_reset(u32 pid);   /* 进程退出时回收 Find 句柄槽 */
int win32_uread(u64 *pml4, u64 va, void *dst, u32 len);
int win32_uwrite(u64 *pml4, u64 va, const void *src, u32 len);

#endif
