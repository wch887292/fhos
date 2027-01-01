#ifndef FHOS_KERNEL64_H
#define FHOS_KERNEL64_H

/* ---------------- 基础类型（64 位） ---------------- */
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
typedef signed int         s32;
typedef signed long        s64;

#define PAGE_2M   0x200000ULL   /* 2MB 页粒度（内核与用户态窗口共用） */
typedef unsigned long      size_t;

#define NULL ((void *)0)
#define TRUE  1
#define FALSE 0

/* ---------------- 端口 IO ---------------- */
static inline void outb(u16 port, u8 val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline u8 inb(u16 port)
{
    u8 v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outw(u16 port, u16 val)
{
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline u16 inw(u16 port)
{
    u16 v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void outl(u16 port, u32 val)
{
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline u32 inl(u16 port)
{
    u32 v;
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void io_wait(void) { outb(0x80, 0); }

static inline void cli(void) { __asm__ volatile("cli"); }
static inline void sti(void) { __asm__ volatile("sti"); }
static inline void hlt(void) { __asm__ volatile("hlt"); }

/* ---------------- string.c ---------------- */
void  *memset(void *dst, int c, size_t n);
void  *memcpy(void *dst, const void *src, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
char  *strcpy(char *dst, const char *src);
char  *strcat(char *dst, const char *src);

/* ---------------- console.c ---------------- */
void console_init(void);
void console_clear(void);
void console_putc(char c);
void console_puts(const char *s);
void console_printf(const char *fmt, ...);
void console_set_color(u8 fg, u8 bg);

#include <stdarg.h>
int  kvsprintf(char *out, int cap, const char *fmt, va_list ap);
int  ksnprintf(char *out, int cap, const char *fmt, ...);

/* ---------------- serial.c ---------------- */
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
int  serial_rx_ready(void);
u8   serial_read(void);

/* ---------------- gdt / idt / pic / pit ---------------- */
void gdt_init(void);
void tss_set_rsp0(u64 rsp0);
u64  tss_get_rsp0(void);
void idt_init(void);
void pic_init(void);
void pic_eoi(u8 irq);
void pit_init(u32 hz);
void pit_sleep_ms(u32 ms);
u32  pit_ticks(void);
void pit_tick(void);

/* ---------------- keyboard.c ---------------- */
void keyboard_init(void);
void keyboard_on_irq(void);
int  keyboard_getchar(void);

/* ---------------- pmm.c ---------------- */
void pmm_init(u64 e820_addr);
void pmm_dump_console(void);
u64  pmm_total_kb(void);
u64  pmm_free_pages(void);
void *pmm_alloc_page(void);
void *pmm_alloc_pages(u64 n);
void *pmm_alloc_2m(void);
void  pmm_free_page(void *p);
void  pmm_free_2m(void *p);
u64  pmm_e820_count(void);
int  pmm_e820_region(u64 idx, u64 *base, u64 *len);

/* ---------------- paging64.c ---------------- */
void paging_init(void);
void paging_identity_map(u64 base, u64 len);
int  paging_map_mmio(u64 phys, u64 len);
int  paging_map_user(u64 virt, u64 phys, u64 len);
int  paging_map_user_live(u64 virt, u64 phys, u64 len);
/* Stage1.6 独立地址空间 */
u64 *paging_create_user_space(void);
int  paging_map_user_in(u64 *pml4, u64 virt, u64 phys, u64 len);
int  paging_map_user_4k(u64 *pml4, u64 virt, u64 phys, u64 flags);
u64  paging_user_phys(u64 *pml4, u64 virt);
int  paging_user_fault_fix(u64 *pml4, u64 addr);
u32  paging_demand_faults(void);
void paging_invlpg(u64 virt);
void paging_switch_cr3(u64 *pml4);
void paging_destroy_user_space(u64 *pml4);
int  paging_kernel_space_lock(void);
void paging_flush_tlb(void);
void *paging_high_address(u64 phys);
u64  paging_kernel_pml4(void);
void paging_reload_cr3(void);
u32  paging_mapped_pages(void);

/* ---------------- thread.c / 调度 ---------------- */
struct thread;
struct process;
struct thread *thread_create(struct process *proc, void (*entry)(void),
                             const char *name);
void  thread_exit(void);
void  thread_block(void);
void  thread_wakeup(struct thread *t);
void  sched_init(void);
void  schedule(void);
void  scheduler_tick(void);
void  sched_set_enabled(int on);
int   sched_is_enabled(void);
struct thread *current_thread(void);

/* ---------------- fhrpc.c ---------------- */
void fhrpc_init(void);
void fhrpc_poll(void);
void fhrpc_log(const char *s);
void fhrpc_printf(const char *fmt, ...);
void fhrpc_on_serial_irq(void);

void kernel_status(char *buf, size_t len);

void klog(const char *fmt, ...);

#endif