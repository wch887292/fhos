#include "kernel.h"

#define PAGE_SIZE     4096u
#define MAX_MEM_MB    512u
#define MAX_PAGES     (MAX_MEM_MB * 1024u * 1024u / PAGE_SIZE)
#define BITMAP_WORDS  (MAX_PAGES / 32u)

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

extern u8 _kernel_end[];

/* 位图：1 = 已占用，0 = 空闲 */
static u32 bitmap[BITMAP_WORDS];
static u32 total_pages = 0;
static u32 usable_pages = 0;
static u32 detected_kb = 0;

static void mark_used(u32 page)
{
    if (page < MAX_PAGES) bitmap[page >> 5] |= (1u << (page & 31));
}

static void mark_free(u32 page)
{
    if (page < MAX_PAGES) bitmap[page >> 5] &= ~(1u << (page & 31));
}

static int is_used(u32 page)
{
    return (bitmap[page >> 5] >> (page & 31)) & 1u;
}

void pmm_init(u32 e820_addr)
{
    struct e820_block *blk = (struct e820_block *)e820_addr;
    u32 i, j;

    /* 全部标为占用，再按 E820 释放可用区 */
    for (i = 0; i < BITMAP_WORDS; i++) bitmap[i] = 0xFFFFFFFFu;

    usable_pages = 0;
    total_pages  = MAX_PAGES;
    detected_kb  = 0;

    for (i = 0; i < blk->count && i < 32; i++) {
        struct e820_entry *e = &blk->entries[i];
        u32 base, len, start_page, end_page, p;

        if (e->type != 1) continue;             /* 只认可用内存 */
        base = e->base_lo;
        len  = e->len_lo;
        if (len == 0) continue;

        if (base + len > detected_kb * 1024u)
            detected_kb = (base + len) / 1024u;

        start_page = (base + PAGE_SIZE - 1) / PAGE_SIZE;
        end_page   = (base + len) / PAGE_SIZE;
        if (end_page > MAX_PAGES) end_page = MAX_PAGES;
        if (start_page >= end_page) continue;

        for (p = start_page; p < end_page; p++) {
            if (is_used(p)) { mark_free(p); usable_pages++; }
        }
    }

    /* 低端 1MB 与内核自身（含 BSS）占用的页全部标记占用 */
    for (j = 0; j < 0x100000u / PAGE_SIZE; j++) {
        if (!is_used(j)) { mark_used(j); usable_pages--; }
    }
    {
        u32 kend = ((u32)_kernel_end + PAGE_SIZE - 1) / PAGE_SIZE;
        for (j = 0; j < kend && j < MAX_PAGES; j++) {
            if (!is_used(j)) { mark_used(j); usable_pages--; }
        }
    }
}

void pmm_dump_console(void)
{
    console_printf("PMM: total=%u KB  usable free=%u KB\n",
                   pmm_total_kb(), pmm_free_pages() * (PAGE_SIZE / 1024));
}

u32 pmm_total_kb(void)
{
    if (detected_kb > 0) return detected_kb;      /* E820 实测值 */
    return total_pages * (PAGE_SIZE / 1024);
}

u32 pmm_free_pages(void)
{
    u32 i, n = 0;
    for (i = 0; i < MAX_PAGES; i++) if (!is_used(i)) n++;
    return n;
}

void *pmm_alloc_page(void)
{
    u32 i;
    for (i = 1; i < MAX_PAGES; i++) {
        if (!is_used(i)) {
            mark_used(i);
            return (void *)(i * PAGE_SIZE);
        }
    }
    return NULL;
}

void pmm_free_page(void *p)
{
    u32 page = (u32)p / PAGE_SIZE;
    if (page < MAX_PAGES && is_used(page)) mark_free(page);
}