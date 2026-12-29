/* ============================================================
 * 64 位 GDT
 *  0x00 null
 *  0x08 内核代码 (DPL0, L=1)
 *  0x10 内核数据 (DPL0)
 *  0x18 用户数据 (DPL3)        -> ring3 用选择子 0x1B
 *  0x20 用户代码 (DPL3, L=1)   -> ring3 用选择子 0x23
 *  0x28 TSS（占两个槽位，16 字节系统段描述符）
 *
 * 注意：用户数据段必须排在用户代码段之前。
 * SYSRET 返回时会按 SS = STAR[63:48]+8、CS = STAR[63:48]+16
 * 计算选择子，天然要求 SS 位于 CS 之前 8 字节。
 * 这样 STAR[63:48] = 0x10 即可得到 CS=0x20|3、SS=0x18|3。
 *
 * TSS 的唯一用途：ring3 -> ring0 发生中断/异常时，
 * CPU 从 TSS.RSP0 取内核栈，否则没有栈可用会直接三重故障。
 * ============================================================ */

#include "kernel.h"

struct gdt_entry {
    u16 limit_lo;
    u16 base_lo;
    u8  base_mid;
    u8  access;
    u8  gran;
    u8  base_hi;
} __attribute__((packed));

struct gdt_ptr {
    u16 limit;
    u64 base;
} __attribute__((packed));

/* 64 位 TSS（104 字节） */
struct tss64 {
    u32 rsv0;
    u64 rsp0;
    u64 rsp1;
    u64 rsp2;
    u64 rsv1;
    u64 ist[7];
    u64 rsv2;
    u16 rsv3;
    u16 iomap_base;
} __attribute__((packed));

static struct gdt_entry gdt[7];        /* TSS 描述符占 5、6 */
static struct gdt_ptr   gp;
static struct tss64     tss;

static void gdt_set(int i, u32 base, u32 limit, u8 access, u8 gran)
{
    gdt[i].base_lo  = (u16)(base & 0xFFFF);
    gdt[i].base_mid = (u8)((base >> 16) & 0xFF);
    gdt[i].base_hi  = (u8)((base >> 24) & 0xFF);
    gdt[i].limit_lo = (u16)(limit & 0xFFFF);
    gdt[i].gran     = (u8)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].access   = access;
}

/* 16 字节系统段描述符（TSS/LDT 用），base 为 64 位 */
static void gdt_set_sysseg(int i, u64 base, u32 limit, u8 access, u8 gran)
{
    u8 *p = (u8 *)&gdt[i];
    int k;

    for (k = 0; k < 16; k++) p[k] = 0;

    p[0] = (u8)(limit & 0xFF);
    p[1] = (u8)((limit >> 8) & 0xFF);
    p[2] = (u8)(base & 0xFF);
    p[3] = (u8)((base >> 8) & 0xFF);
    p[4] = (u8)((base >> 16) & 0xFF);
    p[5] = access;
    p[6] = (u8)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    p[7] = (u8)((base >> 24) & 0xFF);
    /* 第 8-11 字节：完整的 base[32:63]（小端） */
    p[8]  = (u8)((base >> 32) & 0xFF);
    p[9]  = (u8)((base >> 40) & 0xFF);
    p[10] = (u8)((base >> 48) & 0xFF);
    p[11] = (u8)((base >> 56) & 0xFF);
    /* 第 12-15 字节保留，必须为 0 */
}

/* 设置 ring0 栈顶（ring3 进内核时 CPU 用它） */
void tss_set_rsp0(u64 rsp0)
{
    tss.rsp0 = rsp0;
}

u64 tss_get_rsp0(void)
{
    return tss.rsp0;
}

void gdt_init(void)
{
    gp.limit = (u16)(sizeof(gdt) - 1);
    gp.base  = (u64)&gdt;

    gdt_set(0, 0, 0,       0x00, 0x00);   /* null */
    gdt_set(1, 0, 0xFFFFF, 0x9A, 0xAF);   /* 0x08 内核代码 L=1 */
    gdt_set(2, 0, 0xFFFFF, 0x92, 0xCF);   /* 0x10 内核数据 */
    gdt_set(3, 0, 0xFFFFF, 0xF2, 0xCF);   /* 0x18 用户数据 DPL3（必须在代码前） */
    gdt_set(4, 0, 0xFFFFF, 0xFA, 0xAF);   /* 0x20 用户代码 DPL3, L=1 */

    /* TSS：access 0x89 = present | DPL0 | type 9（64 位可用 TSS） */
    memset(&tss, 0, sizeof(tss));
    tss.iomap_base = (u16)sizeof(tss);
    gdt_set_sysseg(5, (u64)&tss, (u32)(sizeof(tss) - 1), 0x89, 0x00);

#ifndef FHOS_HOST_TEST
    __asm__ volatile (
        "lgdt (%0)\n\t"
        /* RETF 先弹出 RIP、再弹出 CS，所以压栈顺序必须是
         * 先压 CS（位于栈较深处），后压 RIP（位于栈顶）。
         * 顺序写反会把目标地址当成段选择子，触发 #GP。 */
        "pushq $0x08\n\t"
        "pushq $1f\n\t"
        "retfq\n\t"
        "1:\n\t"
        "movw $0x10, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %%ax, %%ss\n\t"
        :
        : "r"(&gp)
        : "rax", "memory"
    );

    /* 加载任务寄存器：之后 ring3 进内核才会走 TSS.RSP0 */
    __asm__ volatile("movw $0x28, %%ax; ltr %%ax" ::: "rax", "memory");
#endif
}
