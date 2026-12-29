#ifndef FHOS_KERNEL_H
#define FHOS_KERNEL_H

/* ---------------- 基础类型 ---------------- */
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
typedef signed   int       s32;
typedef unsigned int       size_t;

#define NULL ((void*)0)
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

static inline void io_wait(void) { outb(0x80, 0); }

static inline void cli(void) { __asm__ volatile("cli"); }
static inline void sti(void) { __asm__ volatile("sti"); }
static inline void hlt(void) { __asm__ volatile("hlt"); }

/* ---------------- string.c ---------------- */
void  *memset(void *dst, int c, size_t n);
void  *memcpy(void *dst, const void *src, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);

/* ---------------- console.c (VGA 文本) ---------------- */
void console_init(void);
void console_clear(void);
void console_putc(char c);
void console_puts(const char *s);
void console_printf(const char *fmt, ...);
void console_set_color(u8 fg, u8 bg);

#include <stdarg.h>
int  kvsprintf(char *out, int cap, const char *fmt, va_list ap);
int  ksnprintf(char *out, int cap, const char *fmt, ...);

/* ---------------- serial.c (COM1) ---------------- */
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
int  serial_rx_ready(void);
u8   serial_read(void);

/* ---------------- gdt / idt / pic / pit ---------------- */
void gdt_init(void);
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
int  keyboard_getchar(void);     /* 无输入返回 -1 */

/* ---------------- pmm.c ---------------- */
void pmm_init(u32 e820_addr);
void pmm_dump_console(void);
u32  pmm_total_kb(void);
u32  pmm_free_pages(void);
void *pmm_alloc_page(void);
void  pmm_free_page(void *p);

/* ---------------- fhrpc.c ---------------- */
void fhrpc_init(void);
void fhrpc_poll(void);
void fhrpc_log(const char *s);
void fhrpc_printf(const char *fmt, ...);
void fhrpc_on_serial_irq(void);
void fhrpc_emit_log(const char *s);

/* 供 fhrpc 查询内核状态 */
void kernel_status(char *buf, size_t len);

/* ---------------- 全局日志 ---------------- */
void klog(const char *fmt, ...);

#endif