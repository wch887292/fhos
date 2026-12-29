/* ============================================================
 * boot32 分页表构建（x86-64 四级页表）
 *
 *   PML4[0] → PDPT[0] → PD[0..511]（2MB 大页）
 *   身份映射 0 .. 1GB，内核特权页 US=0
 *
 * 注意 PS 位的层级语义：
 *   PDPT 层的 PS=1 表示 1GB 页（物理地址须 1GB 对齐）
 *   PD   层的 PS=1 表示 2MB 页（物理地址须 2MB 对齐）
 * 本文件只在 PD 层置 PS，切勿在 PDPT 层置 PS。
 *
 * 页表是静态 BSS，物理地址低于 1MB，且已有身份映射覆盖。
 * ============================================================ */

#include "boot32.h"

#define PT_PRESENT  0x01u
#define PT_RW       0x02u
#define PT_US       0x04u
#define PT_PS       0x80u

static u64 pml4[512] __attribute__((aligned(4096)));
static u64 pdpt[512] __attribute__((aligned(4096)));
static u64 pd[512]   __attribute__((aligned(4096)));

void kernel32_main(void)
{
    u32 i;

    /* boot32 的 BSS 不随镜像加载，必须自己清零，
     * 否则页表里残留垃圾 present 位会让 CPU 跳到随机地址 */
    for (i = 0; i < 512; i++) {
        pml4[i] = 0;
        pdpt[i] = 0;
        pd[i]   = 0;
    }

    /* PD：512 个 2MB 大页，身份映射 0 .. 1GB */
    for (i = 0; i < 512; i++) {
        u64 phys = (u64)i * 0x200000ULL;
        pd[i] = phys | PT_PRESENT | PT_RW | PT_PS;
    }

    /* PDPT 第 0 项指向 PD —— 这一层绝不能带 PS 位*/
    pdpt[0] = (u64)(u32)&pd[0] | PT_PRESENT | PT_RW;

    /* PML4 第 0 项指向 PDPT */
    pml4[0] = (u64)(u32)&pdpt[0] | PT_PRESENT | PT_RW;

    /* 交给汇编完成长模式切换（不返回） */
    longmode_launch((u32)&pml4[0]);
}
