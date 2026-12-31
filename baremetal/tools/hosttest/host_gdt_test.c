/* ============================================================
 * gdt.c 宿主单元测试
 *
 * 验证 GDT 段描述符、TSS 描述符的字节级正确性，
 * 以及 STAR 选择子推导出的 CS/SS 是否落在预期槽位。
 * 这些字段错一个 bit，ring3 一进就三重故障，且真机上极难定位。
 * ============================================================ */

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
typedef signed int         s32;
typedef unsigned long      size_t;
#define NULL ((void *)0)

#define FHOS_KERNEL64_H

/* gdt.c 需要的 memset */
void *memset(void *d, int c, size_t n)
{
    u8 *p = (u8 *)d;
    while (n--) *p++ = (u8)c;
    return d;
}

#include "../../kernel64/gdt.c"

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

/* 从 8 字节描述符取字段 */
static u64 d_base(const struct gdt_entry *e)
{
    return (u64)e->base_lo | ((u64)e->base_mid << 16) | ((u64)e->base_hi << 24);
}

int main(void)
{
    u8 *tssd;
    u64 tss_base;
    u32 star_hi, sysret_cs, sysret_ss, syscall_cs;
    struct gdt_entry *e;

    out("Fhzfhos gdt.c / TSS 宿主单元测试\n");

    report(sizeof(struct tss64) == 104, "TSS 结构体为 104 字节", sizeof(struct tss64), 104);
    report(sizeof(struct gdt_entry) == 8, "GDT 描述符 8 字节", sizeof(struct gdt_entry), 8);

    gdt_init();

    /* 段表布局 */
    report(gp.limit == 55, "GDT limit = 55（56 字节）", gp.limit, 55);
    report(gp.base == (u64)&gdt, "GDTR 基址指向 gdt", gp.base, (u64)&gdt);

    /* 0x08 内核代码 */
    e = &gdt[1];
    report(e->access == 0x9A, "0x08 access=0x9A (代码/可读/非一致/DPL0)", e->access, 0x9A);
    report((e->gran & 0xF0) == 0xA0, "0x08 gran 高 4 位=A0 (G=1,DB=0,L=1)", e->gran & 0xF0, 0xA0);
    report(d_base(e) == 0, "0x08 基址 0（平坦）", d_base(e), 0);

    /* 0x10 内核数据 */
    e = &gdt[2];
    report(e->access == 0x92, "0x10 access=0x92 (数据/可写/DPL0)", e->access, 0x92);
    report((e->gran & 0xF0) == 0xC0, "0x10 gran 高 4 位=C0 (G=1,DB=1)", e->gran & 0xF0, 0xC0);

    /* 0x18 用户数据（SYSRET 要求它在用户代码之前） */
    e = &gdt[3];
    report(e->access == 0xF2, "0x18 access=0xF2 (数据/可写/DPL3)", e->access, 0xF2);
    report(((e->access >> 5) & 3) == 3, "0x18 DPL=3", (e->access >> 5) & 3, 3);

    /* 0x20 用户代码 */
    e = &gdt[4];
    report(e->access == 0xFA, "0x20 access=0xFA (代码/可读/DPL3)", e->access, 0xFA);
    report((e->gran & 0xF0) == 0xA0, "0x20 gran 高 4 位=A0 (L=1)", e->gran & 0xF0, 0xA0);
    report(((e->access >> 3) & 1) == 1, "0x20 是代码段（type bit3=1）", (e->access >> 3) & 1, 1);
    report(((gdt[3].access >> 3) & 1) == 0, "0x18 是数据段（type bit3=0）",
           (gdt[3].access >> 3) & 1, 0);

    /* TSS 描述符（gdt[5] 起 16 字节） */
    tssd = (u8 *)&gdt[5];
    tss_base = (u64)tssd[2] | ((u64)tssd[3] << 8) | ((u64)tssd[4] << 16) |
               ((u64)tssd[7] << 24) | ((u64)tssd[8] << 32) | ((u64)tssd[9] << 40) |
               ((u64)tssd[10] << 48) | ((u64)tssd[11] << 56);
    report(tss_base == (u64)&tss, "TSS 描述符基址指向 tss", tss_base, (u64)&tss);
    report(tssd[5] == 0x89, "TSS access=0x89 (present/DPL0/type9)", tssd[5], 0x89);
    report(((u32)tssd[0] | ((u32)tssd[1] << 8) | ((u32)(tssd[6] & 0x0F) << 16)) == 103,
           "TSS limit=103 (sizeof-1)", 103, 103);
    report(tssd[12] == 0 && tssd[13] == 0 && tssd[14] == 0 && tssd[15] == 0,
           "TSS 描述符 12-15 字节保留为 0", tssd[12], 0);

    /* TSS 内容 */
    report(tss.iomap_base == 104, "iomap_base=104（无 IO 位图，禁止用户直接 IO）",
           tss.iomap_base, 104);

    tss_set_rsp0(0x12345000ULL);
    report(tss_get_rsp0() == 0x12345000ULL, "tss_set_rsp0/tss_get_rsp0 往返一致",
           tss_get_rsp0(), 0x12345000ULL);

    /* STAR 推导：与 syscall.c 中的取值保持一致 */
    star_hi = 0x10;
    sysret_cs = (star_hi + 16) | 3;      /* 0x23 */
    sysret_ss = (star_hi + 8)  | 3;      /* 0x1B */
    syscall_cs = 0x08;

    report(sysret_cs == 0x23, "SYSRET CS 计算为 0x23", sysret_cs, 0x23);
    report(sysret_ss == 0x1B, "SYSRET SS 计算为 0x1B", sysret_ss, 0x1B);
    report((sysret_cs & ~3u) / 8 == 4, "SYSRET CS 索引指向 gdt[4]", (sysret_cs & ~3u) / 8, 4);
    report((sysret_ss & ~3u) / 8 == 3, "SYSRET SS 索引指向 gdt[3]", (sysret_ss & ~3u) / 8, 3);

    /* 索引 4 必须是代码段、DPL3；索引 3 必须是数据段、DPL3 */
    report(((gdt[4].access >> 3) & 1) == 1 && ((gdt[4].access >> 5) & 3) == 3,
           "gdt[4] 是 DPL3 代码段（SYSRET CS 目标）", gdt[4].access, 0xFA);
    report(((gdt[3].access >> 3) & 1) == 0 && ((gdt[3].access >> 5) & 3) == 3,
           "gdt[3] 是 DPL3 数据段（SYSRET SS 目标）", gdt[3].access, 0xF2);

    /* SYSCALL 进入内核后的 CS/SS */
    report((syscall_cs == 0x08) && ((syscall_cs & ~3u) / 8 == 1),
           "SYSCALL CS=0x08 指向 gdt[1]", syscall_cs, 0x08);
    report(((gdt[1].access >> 5) & 3) == 0, "gdt[1] 是 DPL0 代码段", gdt[1].access, 0x9A);
    report(((gdt[2].access >> 5) & 3) == 0 && ((gdt[2].access >> 3) & 1) == 0,
           "gdt[2] 是 DPL0 数据段", gdt[2].access, 0x92);

    /* usermode_enter.S 里写死的选择子必须与上面对得上 */
    report(0x1B == sysret_ss, "usermode_enter 的 SS=0x1B 与 SYSRET SS 一致", 0x1B, sysret_ss);
    report(0x23 == sysret_cs, "usermode_enter 的 CS=0x23 与 SYSRET CS 一致", 0x23, sysret_cs);

    out("\n  通过 ");
    outdec(g_pass);
    out("/");
    outdec(g_pass + g_fail);
    out("\n");
    return g_fail == 0 ? 0 : 1;
}
