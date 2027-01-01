/* ============================================================
 * Fhzfhos kernel64 页表子系统（x86-64 四级页表）
 *
 * 层级：PML4 → PDPT（1GB 粒度） → PD（2MB 粒度，PS=1）→ 物理页
 * 本实现只建 PML4 的第 0 项，用 8 个 PD 表覆盖低 8GB，
 * 全部使用 2MB 大页，映射关系简单、查表快。
 *
 * 重要：PS 位只在 PD（2MB 层）有意义；在 PDPT 层置 PS 会变成
 * 1GB 页，要求物理地址 1GB 对齐，否则低位成为保留位触发 #PF。
 *
 * 虚拟/物理分离：
 *   - 身份映射（virt == phys）：内核与 MMIO
 *   - 重映射：把任意 2MB 对齐物理页挂到指定虚拟地址（用户段）
 *
 * 隔离模型：
 *   内核与用户共用低半区地址空间，靠 PTE 的 US 位区分特权级。
 *   ring3 访问 US=0 的页触发 #PF，这是真实有效的用户/内核隔离。
 *   多进程之间的地址空间隔离（独立页表 + CR3 切换）留到后续阶段。
 * ============================================================ */

#include "kernel.h"
#include "usermode.h"

#define PG_P    0x001u
#define PG_RW   0x002u
#define PG_US   0x004u
#define PG_PS   0x080u
#define PG_NX   (1ULL << 63)

#define LARGE_PAGE       (2ULL * 1024ULL * 1024ULL)
#define PD_COUNT         8u                              /* 8 个 PD 表 → 8GB */
#define PAGE_LIMIT       (LARGE_PAGE * 512ULL * PD_COUNT) /* 8GB */
#define KERNEL_HIGH_BASE 0xFFFF800000000000ULL

static u64 kernel_pml4[512]                  __attribute__((aligned(4096)));
static u64 pdpt0[512]                        __attribute__((aligned(4096)));
static u64 pd_tables[PD_COUNT][512]          __attribute__((aligned(4096)));

static u64 virt_pml4_index(u64 virt) { return virt >> 39; }
static u64 virt_pdpt_index(u64 virt) { return (virt >> 30) & 0x1FF; }  /* 1GB */
static u64 virt_pd_index(u64 virt)   { return (virt >> 21) & 0x1FF; }  /* 2MB */
static u64 virt_pt_index(u64 virt)   { return (virt >> 12) & 0x1FF; }  /* 4KB */

void paging_reload_cr3(void)
{
#ifdef FHOS_HOST_TEST
    /* 宿主单元测试：不能真的写 CR3 */
#else
    __asm__ volatile("movq %0, %%cr3" : : "r"(kernel_pml4) : "memory");
#endif
}

/* 建立一张 2MB 大页映射。virt/phys 必须 2MB 对齐，virt 必须低于 8GB。
 * 返回 0 成功，负值表示越界或未对齐。 */
static int map_2m(u64 virt, u64 phys, u64 flags)
{
    u64 pi, gi, mi;

    if ((virt | phys) & (LARGE_PAGE - 1)) return -1;
    if (virt >= PAGE_LIMIT || phys >= PAGE_LIMIT) return -2;

    pi = virt_pml4_index(virt);
    gi = virt_pdpt_index(virt);
    mi = virt_pd_index(virt);

    if (pi != 0) return -3;            /* 只建低半区第 0 项 */
    if (gi >= PD_COUNT) return -4;

    /* 逐级补齐中间表，注意中间层不能带 PS 位 */
    if (!(kernel_pml4[pi] & PG_P))
        kernel_pml4[pi] = (u64)pdpt0 | PG_P | PG_RW;
    if (!(pdpt0[gi] & PG_P))
        pdpt0[gi] = (u64)pd_tables[gi] | PG_P | PG_RW;

    /* 用户可访问的页，其上各级也必须允许用户，
     * 否则硬件在 PDPT/PML4 层就拒绝，叶子页的 US 位根本看不到 */
    if (flags & PG_US) {
        kernel_pml4[pi] |= PG_US;
        pdpt0[gi] |= PG_US;
    }

    pd_tables[gi][mi] = (phys & ~(LARGE_PAGE - 1)) | flags | PG_PS;
    return 0;
}

/* 身份映射 [base, base+len)，虚拟 == 物理，内核权限（US=0） */
void paging_identity_map(u64 base, u64 len)
{
    u64 end, p;

    if (len == 0) return;
    end = base + len;
    if (end < base) return;            /* 溢出保护 */
    if (base >= PAGE_LIMIT) return;
    if (end > PAGE_LIMIT) end = PAGE_LIMIT;

    for (p = base & ~(LARGE_PAGE - 1); p < end; p += LARGE_PAGE)
        map_2m(p, p, PG_P | PG_RW);
}

/* 映射一段 MMIO 物理区（设备寄存器），供内核直接访问 */
int paging_map_mmio(u64 phys, u64 len)
{
    u64 end, p;

    if (len == 0) return -1;
    if (phys >= PAGE_LIMIT) return -1;
    end = phys + len;
    if (end < phys || end > PAGE_LIMIT) end = PAGE_LIMIT;

    for (p = phys & ~(LARGE_PAGE - 1); p < end; p += LARGE_PAGE) {
        if (map_2m(p, p, PG_P | PG_RW) != 0) return -2;
    }

    /* 不能调用 paging_reload_cr3()：那会无条件切回静态 kernel_pml4。
     * 驱动可能在用户进程的系统调用里首次映射 MMIO（如 gfx_init），
     * 一旦把 CR3 换成内核根表，SYSRET 后 ring3 仍用内核 CR3，用户
     * stub/栈全部缺页。这里只刷新当前 CR3 的 TLB；内核低半区 PD 由
     * 所有进程的 PML4[0] 共享，新表项对当前进程和未来进程都可见。 */
#ifndef FHOS_HOST_TEST
    {
        u64 cur_cr3;
        __asm__ volatile("movq %%cr3, %0" : "=r"(cur_cr3));
        __asm__ volatile("movq %0, %%cr3" : : "r"(cur_cr3) : "memory");
    }
#endif
    return 0;
}

/* 把物理页 phys 映射到虚拟地址 virt，标记用户可访问（US=1）。
 * 两者都必须 2MB 对齐。 */
int paging_map_user(u64 virt, u64 phys, u64 len)
{
    u64 end, v, pa;

    if (len == 0) return -1;
    if ((virt & (LARGE_PAGE - 1)) || (phys & (LARGE_PAGE - 1))) return -2;
    if (virt >= PAGE_LIMIT || phys >= PAGE_LIMIT) return -3;

    end = virt + len;
    if (end < virt || end > PAGE_LIMIT) end = PAGE_LIMIT;

    for (v = virt, pa = phys; v < end; v += LARGE_PAGE, pa += LARGE_PAGE) {
        int rc = map_2m(v, pa, PG_P | PG_RW | PG_US);
        if (rc != 0) return rc;
    }

    paging_reload_cr3();
    return 0;
}

/* ------------------------------------------------------------
 * 在“当前真正生效的页表”上建立用户映射
 *
 * 背景：kernel64 自己的 kernel_pml4/pdpt0/pd_tables 与 boot32 在
 * 汇编阶段建好的那套页表是两份不同的内存对象。若两者不一致，
 * 只改 kernel_pml4 再 reload_cr3 在部分路径上并不会成为 CR3，
 * 硬件仍然按旧表判权限，ring3 就会拿到 #PF(err=0x5)。
 *
 * 本函数不依赖 reload：直接读 CR3 取出硬件正在用的 PML4，
 * 顺着已有的 PML4→PDPT→PD 链把 US 位逐级打开，并在 PD 层
 * 写入 2MB 映射，最后只刷新 TLB（重载当前 CR3，不换表）。
 * ------------------------------------------------------------ */

/* 当前生效的 PML4 根物理地址（宿主测试回落为 kernel_pml4） */
static u64 *active_pml4(void)
{
#ifdef FHOS_HOST_TEST
    return kernel_pml4;
#else
    u64 cr3;
    __asm__ volatile("movq %%cr3, %0" : "=r"(cr3));
    return (u64 *)(cr3 & ~0xFFFULL);
#endif
}

/* 只刷新 TLB：把当前 CR3 原值写回，不切换页表 */
void paging_flush_tlb(void)
{
#ifndef FHOS_HOST_TEST
    u64 cr3;
    __asm__ volatile("movq %%cr3, %0" : "=r"(cr3));
    __asm__ volatile("movq %0, %%cr3" : : "r"(cr3) : "memory");
#endif
}

/* 在生效页表上把 [virt, virt+len) 映射到 phys，叶子带 US=1。
 * 要求 PML4/PDPT/PD 三级中间表已由引导阶段建好。 */
int paging_map_user_live(u64 virt, u64 phys, u64 len)
{
    u64 *pml4;
    u64 end, v, pa;

    if (len == 0) return -1;
    if ((virt | phys) & (LARGE_PAGE - 1)) return -2;
    if (virt >= PAGE_LIMIT || phys >= PAGE_LIMIT) return -3;

    end = virt + len;
    if (end < virt || end > PAGE_LIMIT) end = PAGE_LIMIT;

    pml4 = active_pml4();

    for (v = virt, pa = phys; v < end; v += LARGE_PAGE, pa += LARGE_PAGE) {
        u64 pi = virt_pml4_index(v);
        u64 gi = virt_pdpt_index(v);
        u64 mi = virt_pd_index(v);
        u64 e, *pdpt, *pd;

        if (pi != 0) return -4;

        e = pml4[pi];
        if (!(e & PG_P)) return -5;             /* 引导阶段必须已建 PML4 项 */
        pdpt = (u64 *)(e & ~0xFFFULL);

        e = pdpt[gi];
        if (!(e & PG_P)) return -6;             /* 引导阶段必须已建 PDPT 项 */
        if (e & PG_PS) return -7;               /* 1GB 页不支持 */
        pd = (u64 *)(e & ~0xFFFULL);

        /* 逐级补 US，任何一级缺 US，硬件都会在到达叶子前拒绝 */
        pml4[pi] |= PG_US;
        pdpt[gi] |= PG_US;
        pd[mi] = (pa & ~(LARGE_PAGE - 1)) | PG_P | PG_RW | PG_US | PG_PS;
    }

    paging_flush_tlb();
    return 0;
}

/* 按 E820 可用内存建立身份映射 */
void paging_init(void)
{
    u64 i, n = pmm_e820_count();

    for (i = 0; i < n; i++) {
        u64 base, len;
        if (pmm_e820_region(i, &base, &len))
            paging_identity_map(base, len);
    }

    paging_reload_cr3();
}

void *paging_high_address(u64 phys)
{
    return (void *)(KERNEL_HIGH_BASE + phys);   /* 高半区暂未映射 */
}

u64 paging_kernel_pml4(void)
{
    return (u64)kernel_pml4;
}

/* 供诊断输出：已建立映射的 2MB 页数量 */
u32 paging_mapped_pages(void)
{
    u32 gi, mi, n = 0;

    for (gi = 0; gi < PD_COUNT; gi++)
        for (mi = 0; mi < 512; mi++)
            if (pd_tables[gi][mi] & PG_P) n++;
    return n;
}

/* ============================================================
 * Stage1.6：每进程独立地址空间
 *
 * 布局：
 *   PML4[0]  → 共享内核页表（低 8GB 身份映射，US=0）
 *   PML4[1]  → 进程私有 PDPT → 私有 PD（用户段，US=1）
 *              虚拟基址 0x0000008000000000
 *
 * 内核与用户从此不在同一张表里抢同一个 PD 项：
 * 内核 identity 覆盖 0..8GB 不受任何影响，
 * 用户段完全落在 PML4[1]，进程销毁时整槽回收。
 * ============================================================ */

#define USER_PML4_INDEX 1u

/* 新建一个用户地址空间，返回 PML4 根（identity 映射下可直接解引用）。
 * 失败返回 NULL（已分配的中间页会被回收）。 */
u64 *paging_create_user_space(void)
{
    void *pml4p = pmm_alloc_page();
    void *pdptp = pmm_alloc_page();
    void *pdp   = pmm_alloc_page();
    u64  *pml4, *pdpt, *pd;

    if (!pml4p || !pdptp || !pdp) {
        if (pml4p) pmm_free_page(pml4p);
        if (pdptp) pmm_free_page(pdptp);
        if (pdp)   pmm_free_page(pdp);
        return NULL;
    }

    pml4 = (u64 *)pml4p;
    pdpt = (u64 *)pdptp;
    pd   = (u64 *)pdp;
    memset(pml4, 0, 4096);
    memset(pdpt, 0, 4096);
    memset(pd,   0, 4096);

    /* 内核空间：共享内核 PDPT，明确不带 US，ring3 一步都走不进去 */
    pml4[0] = ((u64)pdpt0 | PG_P | PG_RW) & ~(u64)PG_US;

    /* 用户槽：私有 PDPT 与 PD，逐级带 US */
    pml4[USER_PML4_INDEX] = (u64)pdpt | PG_P | PG_RW | PG_US;
    pdpt[0]               = (u64)pd   | PG_P | PG_RW | PG_US;

    return pml4;
}

/* 在指定地址空间里把 [virt, virt+len) 映射到 phys，叶子 2MB 大页带 US。
 * 只允许落在 PML4[1] 用户槽内，内核槽拒绝。 */
int paging_map_user_in(u64 *pml4, u64 virt, u64 phys, u64 len)
{
    u64 end, v, pa;

    if (!pml4 || len == 0) return -1;
    if ((virt | phys) & (LARGE_PAGE - 1)) return -2;

    end = virt + len;
    if (end < virt) return -3;

    for (v = virt, pa = phys; v < end; v += LARGE_PAGE, pa += LARGE_PAGE) {
        u64 pi = virt_pml4_index(v);
        u64 gi = virt_pdpt_index(v);
        u64 mi = virt_pd_index(v);
        u64 e, *pdpt, *pd;

        if (pi != USER_PML4_INDEX) return -4;   /* 内核槽不许放用户页 */

        e = pml4[pi];
        if (!(e & PG_P)) return -5;
        pdpt = (u64 *)(e & ~0xFFFULL);

        e = pdpt[gi];
        if (!(e & PG_P)) return -6;
        if (e & PG_PS) return -7;
        pd = (u64 *)(e & ~0xFFFULL);

        pd[mi] = (pa & ~(LARGE_PAGE - 1)) | PG_P | PG_RW | PG_US | PG_PS;
    }
    return 0;
}

/* ============================================================
 * Stage1.8.2：4KB 页 + 按需分页
 *
 * 2MB 大页的问题很直接：一个 PE 映像再小也要吃掉 2MB 物理页，
 * 而且映像上限被钉死在 2MB。这里把用户段的叶子层下沉到 PT，
 * 换代價是每次查表多一级，换来"页可以一页一页地要"。
 *
 * 两级并存规则：同一个 PD 项要么是 2MB 大页（PS=1），要个 4KB
 * 页表；不能混。用户段里 映像/堆 走 4KB，栈仍走 2MB 大页。
 * ============================================================ */

/* 走到用户段某地址的 PD；create=1 时按需补 PDPT/PD。返回值：
 *  PD 指针 / (u64*)1 表示这里已经是大页 / NULL 表示越界或分配失败 */
static u64 *user_pd(u64 *pml4, u64 virt, int create)
{
    u64 pi = virt_pml4_index(virt), gi = virt_pdpt_index(virt);
    u64 e;
    u64 *pdpt, *pd;
    void *p;

    if (pi != USER_PML4_INDEX) return NULL;

    e = pml4[pi];
    if (!(e & PG_P)) {
        if (!create) return NULL;
        p = pmm_alloc_page();
        if (!p) return NULL;
        memset(p, 0, 4096);
        pml4[pi] = ((u64)p | PG_P | PG_RW | PG_US);
        e = pml4[pi];
    }
    pdpt = (u64 *)(e & ~0xFFFULL);

    e = pdpt[gi];
    if (!(e & PG_P)) {
        if (!create) return NULL;
        p = pmm_alloc_page();
        if (!p) return NULL;
        memset(p, 0, 4096);
        pdpt[gi] = ((u64)p | PG_P | PG_RW | PG_US);
        e = pdpt[gi];
    }
    if (e & PG_PS) return (u64 *)1;          /* 已经是 2MB 大页 */
    (void)pd;
    return (u64 *)(e & ~0xFFFULL);
}

/* 在用户段挂一个 4KB 页。virt/phys 必须 4KB 对齐，virt 落在 PML4[1]。 */
int paging_map_user_4k(u64 *pml4, u64 virt, u64 phys, u64 flags)
{
    u64 *pd, *pt, e;
    u64 mi = virt_pd_index(virt), ti = virt_pt_index(virt);
    void *p;

    if (!pml4) return -1;
    if ((virt | phys) & 0xFFFULL) return -2;
    if (virt_pml4_index(virt) != USER_PML4_INDEX) return -3;

    pd = user_pd(pml4, virt, 1);
    if (!pd) return -4;
    if (pd == (u64 *)1) return -5;           /* 这里已是大页，不能混 */

    e = pd[mi];
    if (e & PG_PS) return -5;
    if (!(e & PG_P)) {
        p = pmm_alloc_page();
        if (!p) return -6;
        memset(p, 0, 4096);
        pd[mi] = ((u64)p | PG_P | PG_RW | PG_US);
        e = pd[mi];
    }
    pt = (u64 *)(e & ~0xFFFULL);
    pt[ti] = (phys & ~0xFFFULL) | PG_P | PG_US | (flags & (PG_RW));
    return 0;
}

/* 反查用户虚拟地址对应的物理地址（按需复制数据到用户空间时要用）。
 * 返回 0 表示没有映射。
 *
 * 必须支持 2MB 大页：用户栈、用户代码窗口这些都是 PD 级 2MB 映射铺的，
 * 只有 PE 镜像是逐页 4K 铺的。早期版本遇到 PG_PS 直接返回 0，结果
 * "内核替用户态读栈上的缓冲区"全部失败 —— 表现为 printf 的每个字符
 * 都不见了，而 .rdata 里的常量字符串照样能打印。 */
u64 paging_user_phys(u64 *pml4, u64 virt)
{
    u64 *pd, *pt, e;

    if (!pml4) return 0;
    pd = user_pd(pml4, virt, 0);
    if (!pd || pd == (u64 *)1) return 0;
    e = pd[virt_pd_index(virt)];
    if (!(e & PG_P)) return 0;
    /* 统一语义：返回"页基址 + 页内偏移"的完整物理地址。
     * 2MB 大页的页内偏移是 21 位，不能只加 12 位 —— 用户栈就落在大页高半部，
     * 只加低 12 位会把数据写到 2MB 页开头（1.8.4 那次"内核读写用户栈全是 0"
     * 的根因）。调用方不要再自己加偏移。 */
    if (e & PG_PS)
        return (e & ~0x1FFFFFULL) + (virt & 0x1FFFFFULL);
    pt = (u64 *)(e & ~0xFFFULL);
    e = pt[virt_pt_index(virt)];
    if (!(e & PG_P)) return 0;
    return (e & ~0xFFFULL) + (virt & 0xFFFULL);
}

/* TLB 单页失效：映射改了这一页之后必须显式清，否则同一页反复缺页 */
void paging_invlpg(u64 virt)
{
#ifndef FHOS_HOST_TEST
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
#else
    (void)virt;
#endif
}

static u32 demand_faults = 0;

u32 paging_demand_faults(void)
{
    return demand_faults;
}

/* 缺页补页：只认用户堆区间（[USER_HEAP_BASE, +USER_HEAP_MAX)）。
 * 别处的缺页一律交回调用方按"真故障"处理 —— 按需分配不能顺手
 * 把任意野地址也映射上，那等于把隔离拆了。 */
int paging_user_fault_fix(u64 *pml4, u64 addr)
{
    u64 va = addr & ~0xFFFULL;
    void *p;
    int rc;

    if (!pml4) return -1;
    if (addr < USER_HEAP_BASE) return -1;
    if (addr >= USER_HEAP_BASE + USER_HEAP_MAX) return -1;

    p = pmm_alloc_page();
    if (!p) return -2;
    memset(p, 0, 4096);

    rc = paging_map_user_4k(pml4, va, (u64)p, PG_RW);
    if (rc != 0) {
        klog("demand: map FAILED va=0x%x%08x rc=%d", (u32)(va >> 32), (u32)va, rc);
        pmm_free_page(p);
        return -3;
    }

    demand_faults++;
    if (demand_faults <= 4 || (demand_faults % 512) == 0)
        klog("demand: #%u va=0x%x%08x -> phys=0x%x",
             demand_faults, (u32)(va >> 32), (u32)va, (u32)(u64)p);
    paging_invlpg(va);
    return 0;
}

/* 切到指定地址空间（写 CR3，同时刷新 TLB） */
void paging_switch_cr3(u64 *pml4)
{
#ifndef FHOS_HOST_TEST
    __asm__ volatile("movq %0, %%cr3" : : "r"((u64)pml4) : "memory");
#else
    (void)pml4;
#endif
}

/* 回收一个用户地址空间：私有 PDPT 下的所有 PD + PDPT 本身 + PML4 根。
 * 不回收用户代码/栈页（由调用方管理）。 */
void paging_destroy_user_space(u64 *pml4)
{
    u64 e;
    u64 *pdpt;
    u32 gi;

    if (!pml4) return;

    e = pml4[USER_PML4_INDEX];
    if (e & PG_P) {
        pdpt = (u64 *)(e & ~0xFFFULL);
        for (gi = 0; gi < 512; gi++) {
            u64 pe = pdpt[gi];
            u64 *pd;
            u32 mi;

            if (!(pe & PG_P)) continue;
            pd = (u64 *)(pe & ~0xFFFULL);

            /* 走 PT 的那些 PD 项：先还 4KB 叶子页，再还 PT 本身；
             * PS=1 的 2MB 页由调用方（代码页/栈页）自己还，不能在这儿动。 */
            for (mi = 0; mi < 512; mi++) {
                u64 de = pd[mi];
                u64 *pt;
                u32 ti;
                if (!(de & PG_P) || (de & PG_PS)) continue;
                pt = (u64 *)(de & ~0xFFFULL);
                for (ti = 0; ti < 512; ti++)
                    if (pt[ti] & PG_P) pmm_free_page((void *)(pt[ti] & ~0xFFFULL));
                pmm_free_page(pt);
            }
            pmm_free_page(pd);
        }
        pmm_free_page(pdpt);
    }
    pmm_free_page(pml4);
}

/* 把内核空间重新锁死：清掉所有 US 位，并把 0..8GB 恢复成纯身份映射。
 * 上一阶段 paging_map_user_live 会往内核 PD 里塞过用户页并点亮 US，
 * 这里全部复位，保证 CR3 切回内核表后没有任何一页对 ring3 开放。 */
int paging_kernel_space_lock(void)
{
    u64 p;
    u32 gi, mi;

    kernel_pml4[0] = (u64)pdpt0 | PG_P | PG_RW;      /* US 清零 */
    for (gi = 0; gi < PD_COUNT; gi++) {
        pdpt0[gi] &= ~(u64)PG_US;
        for (mi = 0; mi < 512; mi++) pd_tables[gi][mi] &= ~(u64)PG_US;
    }

    /* 覆盖旧的重映射：低 8MB 恢复成 virt == phys（内核代码/数据/栈/BSS
     * 全在这段里），其余 E820 映射保持不动，不硬铺满 8GB。 */
    for (p = 0; p < 8ULL * 1024 * 1024; p += LARGE_PAGE)
        map_2m(p, p, PG_P | PG_RW);

    paging_reload_cr3();
    return 0;
}
