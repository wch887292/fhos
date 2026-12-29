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
    u32 base;
} __attribute__((packed));

static struct gdt_entry gdt[6];
static struct gdt_ptr   gp;

static void gdt_set(int i, u32 base, u32 limit, u8 access, u8 gran)
{
    gdt[i].base_lo  = (u16)(base & 0xFFFF);
    gdt[i].base_mid = (u8)((base >> 16) & 0xFF);
    gdt[i].base_hi  = (u8)((base >> 24) & 0xFF);
    gdt[i].limit_lo = (u16)(limit & 0xFFFF);
    gdt[i].gran     = (u8)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].access   = access;
}

void gdt_init(void)
{
    gp.limit = (u16)(sizeof(gdt) - 1);
    gp.base  = (u32)&gdt;

    gdt_set(0, 0, 0,          0x00, 0x00);   /* null */
    gdt_set(1, 0, 0xFFFFF,    0x9A, 0xCF);   /* 0x08 内核代码 */
    gdt_set(2, 0, 0xFFFFF,    0x92, 0xCF);   /* 0x10 内核数据 */
    gdt_set(3, 0, 0xFFFFF,    0xFA, 0xCF);   /* 0x18 用户代码 */
    gdt_set(4, 0, 0xFFFFF,    0xF2, 0xCF);   /* 0x20 用户数据 */
    gdt_set(5, 0, 0xFFFFF,    0x89, 0x00);   /* 0x28 TSS 占位 */

    __asm__ volatile (
        "lgdt (%0)\n\t"
        "ljmp $0x08, $1f\n\t"
        "1:\n\t"
        "movw $0x10, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %%ax, %%ss\n\t"
        :
        : "r"(&gp)
        : "eax", "memory"
    );
}