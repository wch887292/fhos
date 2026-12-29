#ifndef FHOS_WIN32_H
#define FHOS_WIN32_H

#include "kernel.h"

/* ============================================================
 * 最小 Win32 ABI 层（Stage1.8.3）
 *
 * 三层分工：
 *   1) 内核：syscall 表里 SYS_W32_*（真正的实现：写控制台、退出、睡眠……）
 *   2) 用户态 stub 页：每个导出符号一小段胶水，把 Windows 调用约定
 *      （rcx/rdx/r8/r9）翻译成 FhOS 调用约定（rdi/rsi/rdx/r10），
 *      然后 syscall，再 ret —— 用户程序看到的仍是"调了个函数"。
 *   3) 装载器：解析 PE 导入表，把 IAT 每一项指向对应的 stub。
 *
 * 这样用户态永远不直接碰 syscall 号，Windows 程序也不需要改一行代码。
 * ============================================================ */

#define WIN32_STUB_VADDR 0x0000008040000000ULL   /* 用户段 PD[32]：栈上方一页 */
#define WIN32_STUB_PAGE  4096u
#define WIN32_STUB_SLOT  32u                     /* 每个符号占 32 字节 */

/* 建 stub 页 + 解析 image 的导入表并把 IAT 填成 stub 地址。
 * 成功 0；-2..-9 结构性错误；-20..-25 导入表解析/符号未解析。
 * 没有导入表（纯 syscall 的测试 PE）返回 0，不打错误。 */
int win32_patch_imports(u64 *pml4, const u8 *src, u64 file_size);

/* 内核侧读写用户内存（逐页翻译用户地址），成功 0，失败 -1 */
int win32_uread(u64 *pml4, u64 va, void *dst, u32 len);
int win32_uwrite(u64 *pml4, u64 va, const void *src, u32 len);

#endif
