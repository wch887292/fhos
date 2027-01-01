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
#include "win32.h"
#include "thread.h"
#include "proc.h"
#include "usermode.h"
#include "vfs.h"
#include "pe.h"
#include "syscall.h"

#define PAGE_2M   0x200000ULL
#define UM_MAX    4

extern const u8 _binary_user_prog_bin_start[];
extern const u8 _binary_user_prog_bin_end[];
extern const u8 _binary_heap_prog_bin_start[];
extern const u8 _binary_heap_prog_bin_end[];

struct um_rec {
    struct process *p;
    struct thread  *t;
    u64 code_pa;
    u64 stack_pa;
};

static struct um_rec recs[UM_MAX];
static u32 rec_count = 0;
static int alive = 0;

/* kmain 的 TCB 现在由 thread.c 持有（sched_register_main / sched_resync_main） */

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

/* 内置 ring3 程序：复制进独立 2MB 代码页后交给 um_spawn_pages。
 * blob 由链接期 -b binary 生成，两个符号给出起止地址。 */
static int um_spawn_blob(const char *name, u64 mode,
                         const u8 *blob_start, const u8 *blob_end)
{
    u64 code_size = (u64)(blob_end - blob_start);
    void *code_pa;

    if (code_size == 0 || code_size > PAGE_2M) return -1;

    code_pa = pmm_alloc_2m();
    if (!code_pa) return -2;
    memset(code_pa, 0, PAGE_2M);
    memcpy(code_pa, blob_start, code_size);

    return um_spawn_pages(name, code_pa, USER_CODE_VADDR, mode);
}

static int um_spawn(const char *name, u64 mode)
{
    return um_spawn_blob(name, mode,
                         _binary_user_prog_bin_start, _binary_user_prog_bin_end);
}

/* 用户态堆压力程序（Stage1.8.2）：只走缺页补页，不预先映射任何堆页 */
static int um_spawn_heap(const char *name)
{
    return um_spawn_blob(name, 0,
                         _binary_heap_prog_bin_start, _binary_heap_prog_bin_end);
}

/* kmain 上下文注册成线程（真正的 TCB 在 thread.c 里） */
static void register_main_context(void)
{
    sched_register_main();
}

/* 阻塞等待所有已登记用户进程退出，然后回收页表与物理页。
 *
 * Stage1.8.2 修法：不再"每秒一次 schedule() + 信任静态 TCB 一直没被写坏"。
 * 每轮先 sched_resync_main() 把 kmain 拉回干净状态（当前线程、就绪链表、
 * 内核 CR3），再 sti+hlt 让出 CPU，由时钟中断驱动调度；另加看门狗，
 * 万一用户进程真卡死也不会把内核命令行一起拖死。 */
static void um_wait_and_reap(void)
{
    u32 i, k;
    u32 spins = 0;
    int last = -1;

    sched_resync_main();

    while (alive > 0) {
        if (alive != last) { last = alive; spins = 0; }
        /* kmain 的时间片是"极大值"，靠时钟片轮不到自己，必须显式让出一次；
         * 这一步原来就有，去掉就会表现为 hlt 里永远等不到任何切换。 */
        schedule();
        sti();
        hlt();
        sched_resync_main();
        if (++spins > 20000u) {
            /* 宁可泄漏这几个进程的物理页，也不能拆一个还在跑的地址空间 */
            klog("umsched: watchdog - %u user process(es) stuck, kernel returns to shell", alive);
            return;
        }
    }

    /* 确认已在内核页表下，再拆用户地址空间 */
    sched_resync_main();

    for (i = 0; i < rec_count; i++) {
        struct um_rec *r = &recs[i];
        klog("umsched: reap pid=%u '%s' cr3=0x%x",
             r->p->pid, r->p->name, (u32)(u64)r->p->pml4);
        win32_find_reset(r->p->pid);             /* 回收该进程占的 Find 句柄槽 */
        sys_gdi_reset(r->p->pid);                /* 清 GDI DC 文字状态 */
        paging_destroy_user_space(r->p->pml4);   /* 内含 PT 里所有 4KB 叶子页 */
        if (r->code_pa) pmm_free_2m((void *)r->code_pa);
        pmm_free_2m((void *)r->stack_pa);
        /* 内核栈是 KERNEL_STACK_PAGES 页，必须整块还回去（原来只还 1 页） */
        for (k = 0; k < KERNEL_STACK_PAGES; k++)
            if (r->t->stack_base)
                pmm_free_page((void *)(r->t->stack_base + (u64)k * 4096u));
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
    register_main_context();

    /* 建进程期间关掉时钟片轮转：klog/建表都慢，若中途被调度切走，
     * 会出现"进程还没建完就被人挑去跑"的半初始化状态。 */
    sched_set_enabled(0);

    /* 3 个正常进程 + 1 个越权探针进程 */
    for (i = 0; i < 4; i++) {
        nm[0] = 'u'; nm[1] = (char)('0' + i); nm[2] = 0;
        um_spawn(nm, (i == 3) ? 1 : 0);
    }

    klog("umsched: %u user processes ready, %d alive", rec_count, alive);
    sched_set_enabled(1);
    um_wait_and_reap();
    klog("umsched: all user processes finished, kernel alive");
    return 0;
}

/* 从 FAT32 读一个 PE32+ 文件，按 4KB 页装进该进程自己的地址空间，
 * 再 ring3 执行。映像上限由 PE_MAX_IMAGE（32MB）决定，
 * 不再是"一整块 2MB 物理页"。 */
int umsched_run_pe(const char *file)
{
    char nm[32];
    u8 *file_pa = NULL;
    struct process *p;
    struct thread *t;
    void *stack_pa;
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

    /* 文件缓冲仍是 2MB 一块：贴上去的 PE 文件本身不大，
     * 映像"展开后"才可能超过 2MB，那是 pe_map_into 逐页铺的事。 */
    /* 一次读整个文件：vfs_read 单次大块只走一遍簇链。
     * （Stage1.8.4：原来 4KB 一块地读，每块都从起始簇重新遍历簇链，
     *  498KB 的 mingw 程序要 20 多秒才读完。） */
    n = (u32)vfs_read(fd, file_pa, PAGE_2M - 4096);
    if (n != (u32)-1) total = n;
    vfs_close(fd);

    klog("pe: read '%s' %u bytes from FAT32 volume", file, (u32)total);
    if (total == 0) { pmm_free_2m(file_pa); return -5; }

    rec_count = 0;
    register_main_context();
    if (rec_count >= UM_MAX) { pmm_free_2m(file_pa); return -6; }

    for (i = 0; i < sizeof(nm) - 1 && file[i]; i++) nm[i] = file[i];
    nm[i] = 0;

    p = proc_create(nm);
    if (!p) { pmm_free_2m(file_pa); return -7; }

    stack_pa = pmm_alloc_2m();
    if (!stack_pa) { proc_destroy(p); pmm_free_2m(file_pa); return -8; }
    memset(stack_pa, 0, PAGE_2M);
    *(u64 *)((u8 *)stack_pa + PAGE_2M - 8) = 0;

    rc = paging_map_user_in(p->pml4, USER_STACK_BASE, (u64)stack_pa, PAGE_2M);
    if (rc == 0)
        rc = pe_map_into(p->pml4, file_pa, total, &entry, &img_size, &entry_rva);
    /* Stage1.8.3：映像铺好后补导入表 —— Windows 程序靠这一步才能调 API */
    if (rc == 0)
        rc = win32_patch_imports(p->pml4, file_pa, total);
    /* Stage1.8.4：mingw 的启动链第一件事就是读 %gs:0x30（TEB.Self） */
    if (rc == 0)
        rc = win32_setup_teb(p->pml4, p->pid, p->pid, &p->teb);
    if (rc == 0)
        klog("pe: teb ready at 0x%x", (u32)p->teb);
    pmm_free_2m(file_pa);
    if (rc != 0) {
        klog("pe: load FAILED rc=%d", rc);
        proc_destroy(p);
        pmm_free_2m(stack_pa);
        return -9;
    }

    t = thread_create_user(p, entry, USER_STACK_TOP - 8, nm);
    if (!t) {
        proc_destroy(p);
        pmm_free_2m(stack_pa);
        return -10;
    }

    recs[rec_count].p = p;
    recs[rec_count].t = t;
    recs[rec_count].code_pa = 0;            /* 代码页在 PT 里，由 destroy 回收 */
    recs[rec_count].stack_pa = (u64)stack_pa;
    rec_count++;
    alive++;

    klog("pe: '%s' image %u bytes (entry 0x%x rva 0x%x) running in pid=%u",
         file, (u32)img_size, (u32)entry, (u32)entry_rva, p->pid);

    um_wait_and_reap();
    klog("pe: '%s' finished, kernel alive", file);
    return 0;
}

/* Stage1.8.2 演示：跑用户态堆程序（8MB 堆 + 缺页补页计数） */
int umsched_heap_demo(void)
{
    int rc;

    if (alive > 0) return -1;
    rec_count = 0;
    register_main_context();

    rc = um_spawn_heap("heap");
    if (rc != 0) return rc;

    klog("heap: user heap test started (base=0x%x%08x limit=0x%x%08x)",
         (u32)(USER_HEAP_BASE >> 32), (u32)USER_HEAP_BASE,
         (u32)((USER_HEAP_BASE + USER_HEAP_MAX) >> 32),
         (u32)(USER_HEAP_BASE + USER_HEAP_MAX));

    um_wait_and_reap();
    klog("heap: demand faults so far = %u", paging_demand_faults());
    return 0;
}
