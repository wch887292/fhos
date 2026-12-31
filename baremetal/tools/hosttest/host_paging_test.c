/* ============================================================
 * paging64.c 宿主单元测试
 *
 * 把真实的内核页表代码拿到 Linux 用户态编译运行，
 * 再用一个按 x86-64 硬件规则实现的 walker 逐级遍历页表，
 * 验证表结构合法（不会踩保留位）、US 位逐级传播、
 * 覆盖顺序正确。
 *
 * 这是 Fhzfhos 第一个真正"跑起来"的验证，不是静态 grep。
 * 编译：gcc -O1 -DFHOS_HOST_TEST -o /tmp/ptest host_paging_test.c
 * ============================================================ */

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
typedef signed int         s32;
typedef unsigned long      size_t;
#define NULL ((void *)0)

/* 阻止 kernel.h 真正被包含（我们只带入 paging64.c 需要的声明） */
#define FHOS_KERNEL64_H

/* paging64.c 依赖的 PMM 接口：用假数据代替 */
static u64 g_e820[4][2] = {
    { 0x0000000000000000ULL, 0x000000000009F000ULL },  /* 低端常规内存 */
    { 0x0000000000100000ULL, 0x000000003F000000ULL },  /* 1MB 起约 1GB */
    { 0x0000000100000000ULL, 0x0000000100000000ULL },  /* 4GB 起 4GB */
    { 0, 0 }
};
/* 日志在宿主测试里没有串口，吞掉即可 */
void klog(const char *fmt, ...) { (void)fmt; }
u64 pmm_e820_count(void) { return 3; }
int pmm_e820_region(u64 i, u64 *base, u64 *len)
{
    if (i >= 3) return 0;
    if (base) *base = g_e820[i][0];
    if (len)  *len  = g_e820[i][1];
    return 1;
}

/* Stage1.6 独立地址空间接口用到的页分配器：8 个 4KB 页的静态池 */
static u64 g_page_pool[8][512] __attribute__((aligned(4096)));
static int g_page_used[8];
static int g_page_alloc_count;

void *pmm_alloc_page(void)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (!g_page_used[i]) {
            g_page_used[i] = 1;
            g_page_alloc_count++;
            return g_page_pool[i];
        }
    }
    return NULL;
}

void pmm_free_page(void *p)
{
    int i;
    for (i = 0; i < 8; i++) {
        if ((void *)g_page_pool[i] == p) {
            if (g_page_used[i]) g_page_alloc_count--;
            g_page_used[i] = 0;
            return;
        }
    }
}

void *pmm_alloc_2m(void) { return NULL; }

void *memset(void *dst, int c, size_t n);

/* 把被测代码整体包含进来（静态符号也能直接访问） */
#include "../../kernel64/paging64.c"

/* ---------------- 最小输出（直接系统调用，不依赖 libc） ---------------- */
static long sys_write(int fd, const void *buf, unsigned long n)
{
    long r;
    __asm__ volatile("syscall"
                     : "=a"(r)
                     : "a"(1L), "D"((long)fd), "S"(buf), "d"(n)
                     : "rcx", "r11", "memory");
    return r;
}

static unsigned long slen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sys_write(1, s, slen(s)); }

static void outhex(u64 v)
{
    char b[18];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 0; i < 16; i++) {
        int d = (int)((v >> (60 - i * 4)) & 0xF);
        b[2 + i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[17] = 0;
    sys_write(1, b, 18);
}

static void outdec(long v)
{
    char b[24];
    int i = 23;
    int neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    b[i--] = 0;
    if (u == 0) b[i--] = '0';
    while (u) { b[i--] = (char)('0' + (u % 10)); u /= 10; }
    if (neg) b[i--] = '-';
    sys_write(1, b + i + 1, (unsigned long)(23 - i - 1));
}

static int g_pass = 0, g_fail = 0;

static void report(int ok, const char *name, u64 got, u64 want)
{
    if (ok) {
        g_pass++;
        out("  [PASS] "); out(name); out("\n");
    } else {
        g_fail++;
        out("  [FAIL] "); out(name);
        out("   got="); outhex(got);
        out(" want="); outhex(want); out("\n");
    }
}

/* ---------------- 硬件语义的页表遍历器 ---------------- */
#define P_BIT 0x1ULL
#define RW_BIT 0x2ULL
#define US_BIT 0x4ULL
#define PS_BIT 0x80ULL
#define ADDR_MASK_4K 0x000FFFFFFFFFF000ULL
#define ADDR_MASK_2M 0x000FFFFFFFE00000ULL
#define ADDR_MASK_1G 0x000FFFFFC0000000ULL

enum { WALK_OK = 0, WALK_NOMAP = 1, WALK_BADPS = 2, WALK_RSVD = 3, WALK_NOT2M = 4 };

/* 严格按 Intel SDM 的 4 级遍历规则检查 */
static int walk(u64 virt, u64 *out_phys, int *out_user)
{
    u64 pi = virt >> 39, gi, mi, e;
    u64 *pdpt, *pd;

    if (pi > 255) return WALK_NOMAP;          /* 只建低半区 PML4[0] */

    e = kernel_pml4[pi];
    if (!(e & P_BIT)) return WALK_NOMAP;
    if (e & PS_BIT) return WALK_BADPS;        /* PML4 层不允许 PS */
    pdpt = (u64 *)(e & ADDR_MASK_4K);

    gi = (virt >> 30) & 0x1FF;
    e = pdpt[gi];
    if (!(e & P_BIT)) return WALK_NOMAP;
    if (e & PS_BIT) {
        /* 1GB 页：物理地址必须 1GB 对齐，否则低位是保留位 */
        if (e & ~(ADDR_MASK_1G | 0xFFFULL | (1ULL << 63))) return WALK_RSVD;
        if ((e & ADDR_MASK_1G) & 0x3FFFFFFFULL) return WALK_RSVD;
        if (out_phys) *out_phys = (e & ADDR_MASK_1G) + (virt & 0x3FFFFFFFULL);
        if (out_user) *out_user = (int)((kernel_pml4[pi] & US_BIT) && (e & US_BIT));
        return WALK_OK;
    }
    pd = (u64 *)(e & ADDR_MASK_4K);

    mi = (virt >> 21) & 0x1FF;
    e = pd[mi];
    if (!(e & P_BIT)) return WALK_NOMAP;
    if (!(e & PS_BIT)) return WALK_NOT2M;     /* 本设计只用 2MB 页 */

    /* 2MB 页：phys[20:0] 是保留位，必须为 0 */
    if (e & 0x1F0000ULL) return WALK_RSVD;

    if (out_phys) *out_phys = (e & ADDR_MASK_2M) + (virt & 0x1FFFFFULL);
    if (out_user) *out_user = (int)((kernel_pml4[pi] & US_BIT) &&
                                    (pdpt[gi] & US_BIT) && (e & US_BIT));
    return WALK_OK;
}

int main(void)
{
    u64 phys = 0;
    int  user = 0;
    int  rc;
    u64  old4m;
    u64  code_pa = 0x200000ULL;     /* 假装分配到的 2MB 对齐页 */
    u64  stk_pa  = 0x400000ULL;

    out("Fhzfhos paging64 宿主单元测试\n");

    /* --- 1. 极简自检：walker 对空页表应报未映射 --- */
    rc = walk(0x1000, &phys, &user);
    report(rc == WALK_NOMAP, "空页表 walk 返回未映射", (u64)rc, WALK_NOMAP);

    /* --- 2. 身份映射 0..1GB --- */
    paging_identity_map(0, 0x40000000ULL);

    rc = walk(0x0, &phys, &user);
    report(rc == WALK_OK && phys == 0 && user == 0, "身份映射 0x0 -> 0x0 且非用户页",
           phys, 0);

    rc = walk(0x123456, &phys, &user);
    report(rc == WALK_OK && phys == 0x123456, "身份映射 0x123456 页内偏移正确", phys, 0x123456);

    rc = walk(0x3FFFFFFFULL, &phys, &user);
    report(rc == WALK_OK && phys == 0x3FFFFFFFULL, "身份映射上界 0x3FFFFFFF", phys, 0x3FFFFFFFULL);

    rc = walk(0x40000000ULL, &phys, &user);
    report(rc == WALK_NOMAP, "1GB 之后的地址未映射（边界正确）", (u64)rc, WALK_NOMAP);

    /* 覆盖 1GB 内所有 2MB 页，检查没有保留位/PS 层错位 */
    {
        u64 a;
        int bad = 0;
        u64 badat = 0;
        for (a = 0; a < 0x40000000ULL; a += 0x200000ULL) {
            rc = walk(a, &phys, &user);
            if (rc != WALK_OK || phys != a) { bad = 1; badat = a; break; }
        }
        report(!bad, "1GB 范围 512 个 2MB 页身份映射全部合法", badat, 0);
    }

    /* --- 3. 用户页映射（重映射到别的物理页） --- */
    old4m = 0;
    walk(0x400000ULL, &old4m, &user);

    rc = paging_map_user(0x400000ULL, code_pa, 0x200000ULL);
    report(rc == 0, "paging_map_user(0x400000) 返回成功", (u64)rc, 0);

    rc = walk(0x400000ULL, &phys, &user);
    report(rc == WALK_OK && phys == code_pa && user == 1,
           "0x400000 重映射到用户代码页且 US=1", phys, code_pa);
    report(old4m == 0x400000ULL, "重映射前该地址是身份映射（验证覆盖语义）", old4m, 0x400000ULL);

    /* 页内偏移 */
    rc = walk(0x400123ULL, &phys, &user);
    report(rc == WALK_OK && phys == code_pa + 0x123ULL, "用户页页内偏移正确", phys, code_pa + 0x123ULL);

    /* 相邻页不受影响 */
    rc = walk(0x200000ULL, &phys, &user);
    report(rc == WALK_OK && phys == 0x200000ULL && user == 0,
           "相邻 0x200000 仍是内核身份映射（未被污染）", phys, 0x200000ULL);

    rc = walk(0x600000ULL, &phys, &user);
    report(rc == WALK_OK && phys == 0x600000ULL && user == 0,
           "相邻 0x600000 仍是内核身份映射", phys, 0x600000ULL);

    /* --- 4. 用户栈 --- */
    rc = paging_map_user(0x600000ULL, stk_pa, 0x200000ULL);
    report(rc == 0, "paging_map_user(0x600000) 栈映射成功", (u64)rc, 0);

    rc = walk(0x7FFFF0ULL, &phys, &user);
    report(rc == WALK_OK && phys == stk_pa + 0x1FFFF0ULL && user == 1,
           "栈顶 0x7FFFF0 落在用户栈页内", phys, stk_pa + 0x1FFFF0ULL);

    /* 栈顶之上（0x800000）应当未映射，这样栈溢出会立刻 #PF 而不是踩别人 */
    rc = walk(0x800000ULL, &phys, &user);
    report(rc == WALK_NOMAP || (rc == WALK_OK && user == 0),
           "栈顶之上 0x800000 不允许用户访问",
           (u64)rc, WALK_NOMAP);

    /* --- 5. 参数校验 --- */
    rc = paging_map_user(0x401000ULL, code_pa, 0x200000ULL);
    report(rc == -2, "未 2MB 对齐的虚拟地址被拒绝", (u64)rc, (u64)-2);

    rc = paging_map_user(0x400000ULL, 0x201000ULL, 0x200000ULL);
    report(rc == -2, "未 2MB 对齐的物理地址被拒绝", (u64)rc, (u64)-2);

    rc = paging_map_user(0x200000000ULL, code_pa, 0x200000ULL);
    report(rc == -3, "超出 8GB 的虚拟地址被拒绝", (u64)rc, (u64)-3);

    rc = paging_map_user(0x400000ULL, code_pa, 0);
    report(rc == -1, "长度为 0 被拒绝", (u64)rc, (u64)-1);

    /* --- 6. 8GB 上界（第 8 个 PD 的最后一页） --- */
    rc = paging_map_user(0x1FE00000ULL, code_pa, 0x200000ULL);
    report(rc == 0, "8GB 内最后 2MB 页可映射", (u64)rc, 0);
    rc = walk(0x1FE00000ULL, &phys, &user);
    report(rc == WALK_OK && phys == code_pa && user == 1,
           "8GB 边界页遍历正确", phys, code_pa);

    rc = paging_map_user(0x200000000ULL, code_pa, 0x200000ULL);
    report(rc == -3, "8GB 边界外被拒绝", (u64)rc, (u64)-3);

    /* --- 7. MMIO 映射 --- */
    rc = paging_map_mmio(0xFEBF0000ULL, 0x2000);
    report(rc == 0, "AHCI 典型 ABAR 0xFEBF0000 MMIO 映射成功", (u64)rc, 0);
    rc = walk(0xFEBF0000ULL, &phys, &user);
    report(rc == WALK_OK && phys == 0xFEBF0000ULL && user == 0,
           "MMIO 地址可访问且保持内核权限", phys, 0xFEBF0000ULL);

    /* --- 8. E820 全量映射后不产生保留位 --- */
    paging_init();
    {
        u64 a;
        int bad = 0;
        u64 badat = 0;
        for (a = 0; a < 0x100000000ULL; a += 0x200000ULL) {
            rc = walk(a, &phys, &user);
            /* 允许部分空洞未映射，但不允许出现结构错误 */
            if (rc == WALK_BADPS || rc == WALK_RSVD || rc == WALK_NOT2M) {
                bad = 1; badat = a; break;
            }
            if (rc == WALK_OK && phys != a) { bad = 1; badat = a; break; }
        }
        report(!bad, "E820 建表后 0..4GB 无 PS 层级错位/保留位", badat, 0);
    }

    /* --- 9. 中间层绝不能带 PS --- */
    {
        int bad = 0;
        u32 gi;
        for (gi = 0; gi < 8; gi++) {
            if ((pdpt0[gi] & P_BIT) && (pdpt0[gi] & PS_BIT)) bad = 1;
        }
        if ((kernel_pml4[0] & P_BIT) && (kernel_pml4[0] & PS_BIT)) bad = 1;
        report(!bad, "PML4/PDPT 中间层均未置 PS 位", (u64)bad, 0);
    }

    /* --- 10. 中间层已建时必须存在 --- */
    report((kernel_pml4[0] & P_BIT) && (pdpt0[0] & P_BIT) && (pdpt0[3] & P_BIT),
           "PML4[0]/PDPT[0]/PDPT[3] 均已挂表", pdpt0[3], 1);

    /* ================= Stage1.6：独立地址空间 ================= */

    /* --- 11. 新建的用户空间：PML4[1] 私有槽、PML4[0] 共享内核表 --- */
    {
        u64 *root = paging_create_user_space();
        report(root != NULL, "paging_create_user_space 返回非空", (u64)(root != NULL), 1);
        if (root) {
            int us_root = (root[1] & P_BIT) && (root[1] & 0x4ULL);
            int kern_no_us = (root[0] & P_BIT) && !(root[0] & 0x4ULL);
            int same_kern;
            /* 内核槽必须指向内核自己的 PDPT（共享，不复制） */
            same_kern = ((root[0] & 0x000FFFFFFFFFF000ULL) ==
                         ((u64)pdpt0 & 0x000FFFFFFFFFF000ULL));
            report(us_root, "用户空间 PML4[1] 存在且带 US", root[1], 0);
            report(kern_no_us, "内核槽 PML4[0] 不带 US（ring3 进不去）", root[0], 0);
            report(same_kern, "PML4[0] 共享内核 PDPT（不复制）", root[0], (u64)pdpt0);

            /* --- 12. 用户页只能落在 PML4[1]，且叶子带 US --- */
            {
                int rc1 = paging_map_user_in(root, 0x0000008000000000ULL,
                                             0x00200000ULL, 0x200000ULL);
                int rc2 = paging_map_user_in(root, 0x0000000000400000ULL,
                                             0x00400000ULL, 0x200000ULL);
                u64 leaf = 0;
                int leaf_us = 0;
                if (rc1 == 0) {
                    u64 e = root[1];
                    u64 *pdpt = (u64 *)(e & 0x000FFFFFFFFFF000ULL);
                    u64 pe = pdpt[0];
                    u64 *pd = (u64 *)(pe & 0x000FFFFFFFFFF000ULL);
                    leaf = pd[(0x0000008000000000ULL >> 21) & 0x1FF];
                    leaf_us = (leaf & P_BIT) && (leaf & 0x4ULL) && (leaf & PS_BIT);
                }
                report(rc1 == 0, "用户在 0x8000000000 映射成功", (u64)(rc1 == 0), 1);
                report(leaf_us, "用户叶子项 P|US|PS 齐全", leaf, 0);
                report(rc2 == -4, "往内核槽 0x400000 映射被拒绝", (u64)(u32)rc2, (u64)(u32)-4);
            }

            /* --- 13. 回收：三层页全部还回池子 --- */
            {
                int before = g_page_alloc_count;
                paging_destroy_user_space(root);
                report(g_page_alloc_count == before - 3,
                       "destroy 回收 PML4/PDPT/PD 三层页",
                       (u64)g_page_alloc_count, (u64)(before - 3));
            }
        }
    }

    /* --- 14. 内核空间加锁：低 8GB 恢复纯身份映射且全部 US=0 --- */
    {
        int bad = 0;
        u64 at = 0;
        u32 gi, mi;
        paging_kernel_space_lock();
        for (gi = 0; gi < 8; gi++) {
            if (pdpt0[gi] & 0x4ULL) { bad = 1; at = pdpt0[gi]; break; }
            /* 低 8MB（gi==0 的前 4 个 2MB 项）必须恢复成纯身份映射，且不带 US */
            if (gi == 0) {
                for (mi = 0; mi < 512; mi++) {
                    if (mi >= 4) {
                        if (pd_tables[gi][mi] & 0x4ULL) { bad = 1; at = pd_tables[gi][mi]; break; }
                        continue;
                    }
                    u64 e = pd_tables[gi][mi];
                    if (e & 0x4ULL) { bad = 1; at = e; break; }
                    if (e != ((((u64)gi * 512 + mi) * 0x200000ULL) | P_BIT | 0x2ULL | PS_BIT)) {
                        bad = 1; at = e; break;
                    }
                }
            } else {
                for (mi = 0; mi < 512; mi++)
                    if (pd_tables[gi][mi] & 0x4ULL) { bad = 1; at = pd_tables[gi][mi]; break; }
            }
            if (bad) break;
        }
        report(!bad, "内核空间全部 US=0，低 8MB virt==phys", at, 0);
    }

    /* --- 15. 加锁后 walker 仍认为结构合法 --- */
    {
        u64 phys; int user; int rc2 = walk(0x400000ULL, &phys, &user);
        report(rc2 == WALK_OK && phys == 0x400000ULL && user == 0,
               "加锁后 0x400000 身份映射且非用户页", phys, 0x400000ULL);
    }

    out("\n  通过 ");
    outdec(g_pass);
    out("/");
    outdec(g_pass + g_fail);
    out("\n");

    return g_fail == 0 ? 0 : 1;
}
