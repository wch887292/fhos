/* ============================================================
 * 用户态（ring3）启动 —— Stage1.6 独立地址空间版
 *
 * 与 Stage1.5 的区别：用户页不再塞进内核页表，而是放进每个进程
 * 自己的 PML4（PML4[1] 用户槽），进 ring3 前写 CR3 切过去，
 * 用户进程终止后切回内核表。内核低 8GB 身份映射全程不受影响。
 *
 * 关键点：
 *  - 2MB 大页映射要求物理页 2MB 对齐，因此按对齐需求挑页。
 *  - 所有 memset/memcpy 必须在建立映射之前完成（别名陷阱）。
 *  - ring3 进内核靠 TSS.RSP0 提供的内核栈（静态 8KB）。
 *  - 用户程序不在调度器的线程池里，进入前必须挂起轮转，
 *    否则 PIT 中断会把内核栈切走，iretq 帧丢失。
 *  - ring3 触发异常时由 idt.c 交给 kuser_abort_user()，
 *    丢弃用户上下文回到这里，内核继续跑。
 * ============================================================ */

#include "usermode.h"
#include "syscall.h"
#include "proc.h"

#define PAGE_2M          0x200000ULL

/* 独占式运行的用户程序是正常退出（SYS_THREAD_EXIT）还是异常终止 */
int kuser_clean_exit = 0;

/* 由 ld -r -b binary 生成的二进制符号 */
extern const u8 _binary_user_prog_bin_start[];
extern const u8 _binary_user_prog_bin_end[];

/* long usermode_run(u64 *pml4, u64 entry, u64 user_rsp)
 *   切 CR3 并 iretq 进 ring3；成功不返回，用户异常终止时返回 -1 */
extern long usermode_run(void *pml4, u64 entry, u64 user_rsp);

/* ring3 -> ring0 中断时使用，TSS.RSP0 指向它的顶端 */
static u8 ring0_stack[8192] __attribute__((aligned(16)));

int usermode_start(void)
{
    u64 code_size = (u64)(_binary_user_prog_bin_end - _binary_user_prog_bin_start);
    void *code_pa, *stack_pa;
    struct process *p;
    u64 *root;
    int rc;

    if (code_size == 0 || code_size > PAGE_2M) return -1;

    /* --- 用户代码页 --- */
    code_pa = pmm_alloc_2m();
    if (!code_pa) return -2;
    memset(code_pa, 0, PAGE_2M);
    memcpy(code_pa, _binary_user_prog_bin_start, code_size);

    /* --- 用户栈页 --- */
    stack_pa = pmm_alloc_2m();
    if (!stack_pa) return -4;
    memset(stack_pa, 0, PAGE_2M);

    /* 注意：以上所有写入都发生在建立任何映射之前。
     * 一旦先映射 USER_CODE_VADDR，后续按物理地址写入就可能被别名带走。 */

    /* --- 进程对象：自带独立地址空间 --- */
    p = proc_create("init");
    if (!p) return -6;
    root = p->pml4;

    rc = paging_map_user_in(root, USER_CODE_VADDR, (u64)code_pa, PAGE_2M);
    if (rc != 0) {
        klog("usermode: map code FAILED rc=%d", rc);
        proc_destroy(p);
        return -3;
    }

    rc = paging_map_user_in(root, USER_STACK_BASE, (u64)stack_pa, PAGE_2M);
    if (rc != 0) {
        klog("usermode: map stack FAILED rc=%d", rc);
        proc_destroy(p);
        return -5;
    }

    /* --- ring0 栈：ring3 发生中断时 CPU 会切到这里 --- */
    tss_set_rsp0((u64)(ring0_stack + sizeof(ring0_stack)));
    syscall_set_kernel_stack((u64)(ring0_stack + sizeof(ring0_stack)));

    /* --- 挂起轮转，避免用户态上下文被调度器切走 --- */
    sched_set_enabled(0);
    cli();

    proc_set_current(p);
    /* 64 位虚拟地址按高低两段输出，避免 (u32) 截断后显示成 0 */
    klog("usermode: own space pml4=0x%x code_pa=0x%x stack_pa=0x%x",
         (u32)(u64)root, (u32)(u64)code_pa, (u32)(u64)stack_pa);
    klog("usermode: user va code 0x%x%08x stack_top 0x%x%08x",
         (u32)(USER_CODE_VADDR >> 32), (u32)USER_CODE_VADDR,
         (u32)(USER_STACK_TOP >> 32), (u32)USER_STACK_TOP);

    *(u64 *)((u8 *)stack_pa + PAGE_2M - 8) = 0;   /* mode=0：内核写在栈顶前一格 */
    kuser_clean_exit = 0;
    /* 独占式进 ring3 不经过 sched_switch，这里自己清掉残留的 GS 基址，
     * 免得沿用上一个进程的 TEB 指针。 */
    extern u64 g_user_gs_base;
    g_user_gs_base = 0;
    rc = usermode_run(root, USER_CODE_VADDR, USER_STACK_TOP - 8);

    /* --- 只有用户进程异常终止才会回到这里 --- */
    paging_reload_cr3();          /* 切回内核地址空间 */
    proc_set_current(NULL);
    proc_release(p);              /* 摘掉 PCB 记录 */
    paging_destroy_user_space(root);   /* 回收 PML4/PDPT/PD 三层页 */
    pmm_free_2m(code_pa);              /* 这两块当初是 pmm_alloc_2m 拿的，必须按 2MB 还 */
    pmm_free_2m(stack_pa);

    sched_set_enabled(1);
    sti();

    if (kuser_clean_exit)
        klog("usermode: user program exited cleanly (syscall), kernel alive");
    else
        klog("usermode: process terminated (rc=%d), kernel still alive", (int)rc);
    return 0;
}
