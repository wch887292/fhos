/* ============================================================
 * 多进程并发 + 调度器 CR3 切换（Stage1.7）
 *
 * 目标：让"进程"真正常态化 —— 多个 ring3 进程同时在就绪队列里轮转，
 * 每次上下文切换都把 CR3 换成目标线程所属进程的页表根，
 * ring3 -> ring0 的落地栈也跟着换（per-thread TSS.RSP0）。
 *
 * 实现要点：
 *  1. 用户线程的初始内核栈上预先摆好一个 iretq 帧，
 *     switch_to 的 ret 落到 user_thread_stub，由它 iretq 进 ring3。
 *     用户线程与内核线程因此共用同一套 switch_to，没有特殊路径。
 *  2. 每个用户进程有自己的 PML4（内核低半区共享），
 *     用户代码/栈各占一块 2MB 物理页。
 *  3. 退出（syscall 或异常）都走 thread_exit：登记死亡后重新调度，
 *     永远不会回到用户上下文。资源在等待方线程里统一回收。
 *  4. kmain 主流程本身也被登记成一个线程（sched_adopt），
 *     否则第一次切换就再也回不来。
 * ============================================================ */

#include "umsched.h"
#include "thread.h"
#include "proc.h"
#include "usermode.h"
#include "vfs.h"
#include "pe.h"

#define PAGE_2M   0x200000ULL
#define UM_MAX    4

extern const u8 _binary_user_prog_bin_start[];
extern const u8 _binary_user_prog_bin_end[];

struct um_rec {
    struct process *p;
    struct thread  *t;
    u64 code_pa;
    u64 stack_pa;
};

static struct um_rec recs[UM_MAX];
static u32 rec_count = 0;
static int alive = 0;

/* kmain 自己的上下文也要有个线程记录，才能被调度器切走再切回来 */
static struct thread main_thread;
static int main_registered = 0;

int umsched_alive(void)
{
    return alive;
}

void umsched_thread_died(void)
{
    if (alive > 0) alive--;
}

/* 用一块已经准备好的 2MB 代码页 + 新栈页建进程/线程。
 * mode 写在用户栈顶前一格：0 = 跑几轮后 syscall 退出，1 = 越权探针。 */
static int um_spawn_pages(const char *name, void *code_pa, u64 entry, u64 mode)
{
    void *stack_pa;
    struct process *p;
    struct thread *t;
    int rc;

    if (rec_count >= UM_MAX) return -1;

    stack_pa = pmm_alloc_2m();
    if (!stack_pa) return -3;
    memset(stack_pa, 0, PAGE_2M);
    *(u64 *)((u8 *)stack_pa + PAGE_2M - 8) = mode;

    p = proc_create(name);
    if (!p) { pmm_free_2m(stack_pa); return -4; }

    rc = paging_map_user_in(p->pml4, USER_CODE_VADDR, (u64)code_pa, PAGE_2M);
    if (rc == 0)
        rc = paging_map_user_in(p->pml4, USER_STACK_BASE, (u64)stack_pa, PAGE_2M);
    if (rc != 0) {
        proc_destroy(p);
        pmm_free_2m(stack_pa);
        return -5;
    }

    t = thread_create_user(p, entry, USER_STACK_TOP - 8, name);
    if (!t) {
        proc_destroy(p);
        pmm_free_2m(stack_pa);
        return -6;
    }

    recs[rec_count].p = p;
    recs[rec_count].t = t;
    recs[rec_count].code_pa = (u64)code_pa;
    recs[rec_count].stack_pa = (u64)stack_pa;
    rec_count++;
    alive++;

    klog("umsched: spawn pid=%u tid=%u '%s' cr3=0x%x entry=0x%x%08x mode=%u",
         p->pid, (u32)t->tid, name, (u32)(u64)p->pml4,
         (u32)(entry >> 32), (u32)entry, (u32)mode);
    return 0;
}

/* 内置 ring3 程序：复制进独立代码页后交给 um_spawn_pages */
static int um_spawn(const char *name, u64 mode)
{
    u64 code_size = (u64)(_binary_user_prog_bin_end - _binary_user_prog_bin_start);
    void *code_pa;

    if (code_size == 0 || code_size > PAGE_2M) return -1;

    code_pa = pmm_alloc_2m();
    if (!code_pa) return -2;
    memset(code_pa, 0, PAGE_2M);
    memcpy(code_pa, _binary_user_prog_bin_start, code_size);

    return um_spawn_pages(name, code_pa, USER_CODE_VADDR, mode);
}

/* kmain 上下文注册成线程，否则第一次调度就回不来了 */
static void register_main_context(void)
{
    if (current_thread()) { main_registered = 1; return; }

    memset(&main_thread, 0, sizeof(main_thread));
    main_thread.tid = 0xFFFFFFFFu;              /* 不占线程池槽位 */
    main_thread.state = THREAD_RUNNING;
    main_thread.cr3 = 0;                        /* 0 = 内核地址空间 */
    main_thread.kstack_top = tss_get_rsp0();
    main_thread.slice = 0xFFFFFFFFu;            /* 每轮重新续命，不被时钟片钉死 */
    main_thread.is_user = 0;
    memcpy(main_thread.name, "kmain", 6);
    sched_adopt(&main_thread);
    main_registered = 1;
}

/* 阻塞等待所有已登记用户进程退出，然后回收页表与物理页 */
static void um_wait_and_reap(void)
{
    u32 i;

    while (alive > 0) {
        main_thread.slice = 0xFFFFFFFFu;
        schedule();
    }

    /* 此时已回到内核地址空间（CR3 恢复），可以安全拆用户页表 */
    for (i = 0; i < rec_count; i++) {
        struct um_rec *r = &recs[i];
        klog("umsched: reap pid=%u '%s' cr3=0x%x",
             r->p->pid, r->p->name, (u32)(u64)r->p->pml4);
        paging_destroy_user_space(r->p->pml4);
        pmm_free_2m((void *)r->code_pa);
        pmm_free_2m((void *)r->stack_pa);
        pmm_free_page((void *)r->t->stack_base);
        proc_release(r->p);
        memset(r, 0, sizeof(*r));
    }
    rec_count = 0;
}

int umsched_demo(void)
{
    char nm[8];
    u32 i;

    if (alive > 0) return -1;
    rec_count = 0;
    if (!main_registered) register_main_context();

    /* 3 个正常进程 + 1 个越权探针进程 */
    for (i = 0; i < 4; i++) {
        nm[0] = 'u'; nm[1] = (char)('0' + i); nm[2] = 0;
        um_spawn(nm, (i == 3) ? 1 : 0);
    }

    klog("umsched: %u user processes ready, %d alive", rec_count, alive);
    um_wait_and_reap();
    klog("umsched: all user processes finished, kernel alive");
    return 0;
}

/* 从 FAT32 读一个 PE32+ 文件，装载到用户地址空间后 ring3 执行 */
int umsched_run_pe(const char *file)
{
    char nm[32];
    u8 *file_pa = NULL, *img_pa = NULL;
    u64 entry = 0, img_size = 0, entry_rva = 0, total = 0;
    u32 i, n;
    int fd, rc;

    if (alive > 0) return -1;
    if (!fat32_mounted()) return -2;

    fd = vfs_open(file, VFS_READ);
    if (fd < 0) return -3;

    file_pa = (u8 *)pmm_alloc_2m();
    if (!file_pa) { vfs_close(fd); return -4; }
    memset(file_pa, 0, PAGE_2M);

    while (total + 4096 < PAGE_2M &&
           (n = (u32)vfs_read(fd, file_pa + total, 4096)) > 0)
        total += n;
    vfs_close(fd);

    klog("pe: read '%s' %u bytes from FAT32 volume", file, (u32)total);
    if (total == 0) { pmm_free_2m(file_pa); return -5; }

    img_pa = (u8 *)pmm_alloc_2m();
    if (!img_pa) { pmm_free_2m(file_pa); return -6; }

    rc = pe_load(file_pa, total, img_pa, &entry, &img_size, &entry_rva);
    pmm_free_2m(file_pa);                 /* 文件缓冲用完立即还回 */
    if (rc != 0) {
        klog("pe: load FAILED rc=%d", rc);
        pmm_free_2m(img_pa);
        return -7;
    }
    klog("pe: image laid out, size=%u entry=0x%x (rva 0x%x)",
         (u32)img_size, (u32)entry, (u32)entry_rva);

    rec_count = 0;
    if (!main_registered) register_main_context();

    /* 文件名 8.3 转个短名字当进程名 */
    for (i = 0; i < sizeof(nm) - 1 && file[i]; i++) nm[i] = file[i];
    nm[i] = 0;

    rc = um_spawn_pages(nm, img_pa, entry, 0);
    if (rc != 0) { pmm_free_2m(img_pa); return -8; }

    um_wait_and_reap();
    klog("pe: '%s' finished, kernel alive", file);
    return 0;
}
