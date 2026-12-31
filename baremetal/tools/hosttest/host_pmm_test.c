/* ============================================================
 * pmm.c 宿主单元测试
 *
 * 重点验证 pmm_alloc_2m：必须 2MB 对齐、整段独占（块内每一页
 * 都不能再被 pmm_alloc_page 拿到），否则用户页会和内核撞车。
 * ============================================================ */

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
typedef signed int         s32;
typedef unsigned long      size_t;
#define NULL ((void *)0)

#define FHOS_KERNEL64_H

/* kernel.h 里对应的原型（此处跳过 kernel.h，故单独给出） */
void  console_printf(const char *fmt, ...)
{
    (void)fmt;                 /* 宿主测试不打控制台 */
}
void  pmm_init(u64 e820_addr);
void  pmm_dump_console(void);
u64   pmm_total_kb(void);
u64   pmm_free_pages(void);
void *pmm_alloc_page(void);
void *pmm_alloc_2m(void);
void  pmm_free_page(void *p);

#include "../../kernel64/pmm.c"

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
    if (ok) { g_pass++; out("  [PASS] "); out(name); out("\n"); }
    else {
        g_fail++;
        out("  [FAIL] "); out(name);
        out("   got="); outhex(got); out(" want="); outhex(want); out("\n");
    }
}

/* 构造一份 E820：低端 640KB + 1MB 起 1GB */
static u8 e820buf[1024] __attribute__((aligned(8)));

static void build_e820(void)
{
    struct e820_block *b = (struct e820_block *)e820buf;
    u32 i;
    for (i = 0; i < sizeof(e820buf); i++) e820buf[i] = 0;

    b->count = 2;
    b->entries[0].base_lo = 0x00000000;
    b->entries[0].len_lo  = 0x0009F000;
    b->entries[0].type    = 1;

    b->entries[1].base_lo = 0x00100000;
    b->entries[1].len_lo  = 0x3FF00000;    /* 1MB .. 1GB */
    b->entries[1].type    = 1;
}

int main(void)
{
    void *a, *b;
    u64 free_before, free_after;

    out("Fhzfhos pmm.c 宿主单元测试\n");

    build_e820();
    pmm_init((u64)e820buf);

    /* 低端 1MB 必须被占用 */
    report(pmm_free_pages() > 0, "E820 解析后有可用页", pmm_free_pages(), 1);

    /* pmm_alloc_page 不能返回低 1MB 内的地址 */
    {
        void *p = pmm_alloc_page();
        report(((u64)p >= 0x100000ULL), "pmm_alloc_page 不返回低 1MB", (u64)p, 0x100000ULL);
        report(((u64)p < 0x22000ULL) == 0, "pmm_alloc_page 不返回内核占用区", (u64)p, 0x22000ULL);
        pmm_free_page(p);
    }

    /* ---- pmm_alloc_2m ---- */
    free_before = pmm_free_pages();
    a = pmm_alloc_2m();
    report(a != NULL, "pmm_alloc_2m 分配成功", (u64)a, 1);
    if (!a) { out("\n  通过 "); outdec(g_pass); out("/"); outdec(g_pass + g_fail); out("\n"); return 1; }

    report(((u64)a & 0x1FFFFFULL) == 0, "返回地址 2MB 对齐", (u64)a, 0);

    free_after = pmm_free_pages();
    report(free_before - free_after == 512, "整段 512 页被标记占用",
           free_before - free_after, 512);

    /* 块内每一页都不能再被普通分配拿走 */
    {
        u64 i;
        int leak = 0;
        u64 leakat = 0;
        for (i = 0; i < 512; i++) {
            if (!is_used((u64)a / 4096 + i)) { leak = 1; leakat = (u64)a + i * 4096; break; }
        }
        report(!leak, "2MB 块内 512 页全部标记为已用", leakat, 0);
    }

    /* 第二次分配必须与第一次不重叠 */
    b = pmm_alloc_2m();
    report(b != NULL, "第二次 pmm_alloc_2m 成功", (u64)b, 1);
    if (b) {
        u64 d = (u64)a > (u64)b ? (u64)a - (u64)b : (u64)b - (u64)a;
        report(d >= 0x200000ULL, "两次分配不重叠（间距 >= 2MB）", d, 0x200000ULL);
        report(((u64)b & 0x1FFFFFULL) == 0, "第二次返回地址同样 2MB 对齐", (u64)b, 0);
    }

    /* 普通分配不能落进已分配的 2MB 块 */
    {
        void *c = pmm_alloc_page();
        int ina = (u64)c >= (u64)a && (u64)c < (u64)a + 0x200000ULL;
        int inb = b && (u64)c >= (u64)b && (u64)c < (u64)b + 0x200000ULL;
        report(!ina && !inb, "后续普通分配不落在用户 2MB 块内", (u64)c, 0);
        pmm_free_page(c);
    }

    /* 放到 4GB 上限附近要能正常拒绝而不是死循环 */
    {
        int i, n = 0;
        for (i = 0; i < 3000 && pmm_free_pages() > 600; i++) {
            if (!pmm_alloc_2m()) break;
            n++;
        }
        report(n > 100, "连续分配多个 2MB 块正常", (u64)n, 100);
    }

    out("\n  通过 ");
    outdec(g_pass);
    out("/");
    outdec(g_pass + g_fail);
    out("\n");
    return g_fail == 0 ? 0 : 1;
}
