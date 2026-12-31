/* ============================================================
 * Fhzfhos kernel64 物理内存管理器（64 位 PFN）
 * - E820 区间解析，位图按页粒度管理
 * - 页帧号 PFN 与物理地址一律使用 u64
 * - 位图静态覆盖 4GB 物理内存；PFN 宽度按 u64 设计，
 *   更高内存的直接映射与分配在后续阶段完善（见开发路线）
 * ============================================================ */

#include "kernel.h"

#define PAGE_SIZE    4096u
#define MAX_MEM_MB   4096ULL
#define MAX_PAGES    (MAX_MEM_MB * 1024ULL * 1024ULL / PAGE_SIZE)
#define BITMAP_WORDS (MAX_PAGES / 32ULL)

/* E820 条目（BIOS 布局，24 字节） */
struct e820_entry {
    u32 base_lo;
    u32 base_hi;
    u32 len_lo;
    u32 len_hi;
    u32 type;
    u32 acpi;
} __attribute__((packed));

struct e820_block {
    u32 count;
    u32 pad[3];
    struct e820_entry entries[32];
} __attribute__((packed));

#ifndef FHOS_HOST_TEST
extern u8 _kernel64_end[];
#endif

static u32 bitmap[BITMAP_WORDS];
static u64 usable_pages = 0;
static u64 detected_kb  = 0;
static struct e820_block *e820_blk = NULL;

static void mark_used(u64 page)
{
    if (page < MAX_PAGES) bitmap[page >> 5] |= (1u << (page & 31));
}

static void mark_free(u64 page)
{
    if (page < MAX_PAGES) bitmap[page >> 5] &= ~(1u << (page & 31));
}

static int is_used(u64 page)
{
    return (bitmap[page >> 5] >> (page & 31)) & 1u;
}

void pmm_init(u64 e820_addr)
{
    struct e820_block *blk = (struct e820_block *)e820_addr;
    u64 i, j;
    e820_blk = blk;

    for (i = 0; i < BITMAP_WORDS; i++) bitmap[i] = 0xFFFFFFFFu;

    usable_pages = 0;
    detected_kb  = 0;

    for (i = 0; i < blk->count && i < 32; i++) {
        struct e820_entry *e = &blk->entries[i];
        u64 base, len, start_page, end_page, p;

        if (e->type != 1) continue;
        base = (u64)e->base_lo | ((u64)e->base_hi << 32);
        len  = (u64)e->len_lo  | ((u64)e->len_hi  << 32);
        if (len == 0) continue;

        if (base + len > detected_kb * 1024ull)
            detected_kb = (base + len) / 1024ull;

        start_page = (base + PAGE_SIZE - 1) / PAGE_SIZE;
        end_page   = (base + len) / PAGE_SIZE;
        if (end_page > MAX_PAGES) end_page = MAX_PAGES;
        if (start_page >= end_page) continue;

        for (p = start_page; p < end_page; p++) {
            if (is_used(p)) { mark_free(p); usable_pages++; }
        }
    }

    /* 低端 1MB 与内核自身占用 */
    for (j = 0; j < 0x100000u / PAGE_SIZE; j++) {
        if (!is_used(j)) { mark_used(j); usable_pages--; }
    }
    {
#ifdef FHOS_HOST_TEST
        u64 kend = 0x22000ULL / PAGE_SIZE;      /* 宿主测试用固定内核末尾 */
#else
        u64 kend = ((u64)_kernel64_end + PAGE_SIZE - 1) / PAGE_SIZE;
#endif
        for (j = 0; j < kend && j < MAX_PAGES; j++) {
            if (!is_used(j)) { mark_used(j); usable_pages--; }
        }
    }
}

void pmm_dump_console(void)
{
    console_printf("PMM: total=%u KB  free=%u KB\n",
                   (u32)pmm_total_kb(),
                   (u32)(pmm_free_pages() * (PAGE_SIZE / 1024)));
}

u64 pmm_total_kb(void)
{
    if (detected_kb > 0) return detected_kb;
    return (u64)MAX_PAGES * (PAGE_SIZE / 1024);
}

u64 pmm_free_pages(void)
{
    u64 i, n = 0;
    for (i = 0; i < MAX_PAGES; i++) if (!is_used(i)) n++;
    return n;
}

void *pmm_alloc_page(void)
{
    u64 i;
    for (i = 1; i < MAX_PAGES; i++) {
        if (!is_used(i)) {
            mark_used(i);
            return (void *)(u64)(i * PAGE_SIZE);
        }
    }
    return NULL;
}

/* 分配 n 个连续 4KB 页（首次适应），用于内核栈等多页连续缓冲区。 */
void *pmm_alloc_pages(u64 n)
{
    u64 i, run = 0, start = 0, j;

    if (n == 0) return NULL;
    for (i = 1; i < MAX_PAGES; i++) {
        if (!is_used(i)) {
            if (run == 0) start = i;
            if (++run == n) {
                for (j = start; j < start + n; j++) mark_used(j);
                return (void *)(start * PAGE_SIZE);
            }
        } else {
            run = 0;
        }
    }
    return NULL;
}

/* 分配一整块 2MB 对齐、整段空闲的物理内存，并把整段标记为已用。
 * 供需要 2MB 大页映射的用户代码/栈使用：这段物理页必须独占，
 * 否则内核后续分配到其中某一页时会和用户映射撞车。 */
void *pmm_alloc_2m(void)
{
    const u64 pages = (2ULL * 1024ULL * 1024ULL) / PAGE_SIZE;   /* 512 */
    u64 base, i;

    for (base = 0; base + pages <= MAX_PAGES; base += pages) {
        int ok = 1;
        for (i = 0; i < pages; i++) {
            if (is_used(base + i)) { ok = 0; break; }
        }
        if (ok) {
            for (i = 0; i < pages; i++) mark_used(base + i);
            return (void *)(u64)(base * PAGE_SIZE);
        }
    }
    return NULL;
}

/* 释放 pmm_alloc_2m 整块：一次还 512 页，避免大页只还 1 页造成的泄漏 */
void pmm_free_2m(void *p)
{
    const u64 pages = (2ULL * 1024ULL * 1024ULL) / PAGE_SIZE;
    u64 base = (u64)p / PAGE_SIZE, i;

    if (!p || ((u64)p & 0x1FFFFFULL)) return;        /* 非 2MB 对齐则拒绝 */
    for (i = 0; i < pages && base + i < MAX_PAGES; i++)
        if (is_used(base + i)) mark_free(base + i);
}

void pmm_free_page(void *p)
{
    u64 page = (u64)p / PAGE_SIZE;
    if (page < MAX_PAGES && is_used(page)) mark_free(page);
}

/* ---------- E820 区间迭代（供页表子系统遍历可用内存） ---------- */

u64 pmm_e820_count(void)
{
    return e820_blk ? e820_blk->count : 0;
}

/* 取第 idx 个可用区间（type==1），写入 base/len；越界返回 0 */
int pmm_e820_region(u64 idx, u64 *base, u64 *len)
{
    u64 i, n = 0;
    if (!e820_blk) return 0;
    for (i = 0; i < e820_blk->count && i < 32; i++) {
        struct e820_entry *e = &e820_blk->entries[i];
        if (e->type != 1) continue;
        if (n == idx) {
            *base = (u64)e->base_lo | ((u64)e->base_hi << 32);
            *len  = (u64)e->len_lo  | ((u64)e->len_hi  << 32);
            return 1;
        }
        n++;
    }
    return 0;
}
