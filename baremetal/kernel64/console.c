#include "kernel.h"
#include <stdarg.h>

#define VGA_MEM   ((volatile u16 *)0xB8000)
#define VGA_COLS  80
#define VGA_ROWS  25

static u32 cur_row = 0;
static u32 cur_col = 0;
static u8  attr    = 0x0F;   /* 黑底亮白 */

void console_set_color(u8 fg, u8 bg)
{
    attr = (u8)((bg << 4) | (fg & 0x0F));
}

static void console_scroll(void)
{
    u32 i;
    for (i = 0; i < (VGA_ROWS - 1) * VGA_COLS; i++)
        VGA_MEM[i] = VGA_MEM[i + VGA_COLS];
    for (i = (VGA_ROWS - 1) * VGA_COLS; i < VGA_ROWS * VGA_COLS; i++)
        VGA_MEM[i] = ((u16)attr << 8) | ' ';
    cur_row = VGA_ROWS - 1;
    cur_col = 0;
}

void console_clear(void)
{
    u32 i;
    for (i = 0; i < VGA_ROWS * VGA_COLS; i++)
        VGA_MEM[i] = ((u16)attr << 8) | ' ';
    cur_row = 0;
    cur_col = 0;
}

void console_init(void)
{
    console_set_color(0x0F, 0x00);
    console_clear();
}

void console_putc(char c)
{
    if (c == '\n') {
        cur_col = 0;
        cur_row++;
    } else if (c == '\r') {
        cur_col = 0;
    } else if (c == '\t') {
        cur_col = (cur_col + 4) & ~3u;
        if (cur_col >= VGA_COLS) { cur_col = 0; cur_row++; }
    } else if (c == '\b') {
        if (cur_col > 0) cur_col--;
    } else {
        VGA_MEM[cur_row * VGA_COLS + cur_col] = ((u16)attr << 8) | (u8)c;
        cur_col++;
        if (cur_col >= VGA_COLS) { cur_col = 0; cur_row++; }
    }
    if (cur_row >= VGA_ROWS) console_scroll();

    /* Stage2.0：VGA 文本控制台镜像到 COM1，
     * 让无头自动化（qfs.py）能读到提示符、命令回显与 ls/cat 结果。
     * 串口未初始化时写 THR 在 QEMU 下同样可收，真机早期字符可能丢弃，无害。 */
    if (c == '\n') serial_putc('\r');
    serial_putc(c);
}

void console_puts(const char *s)
{
    while (*s) console_putc(*s++);
}

static void emit_num(u32 v, u32 base, int pad, char *buf, int *pos)
{
    char tmp[16];
    int  n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) {
        u32 d = v % base;
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + (d - 10));
        v /= base;
    }
    while (pad > n) { pad--; buf[(*pos)++] = '0'; }
    while (n) buf[(*pos)++] = tmp[--n];
}

/* 通用格式化：返回写入长度（不含结尾 0） */
int kvsprintf(char *out, int cap, const char *fmt, va_list ap)
{
    int pos = 0;
    int limit = cap - 1;

    while (*fmt && pos < limit) {
        if (*fmt != '%') { out[pos++] = *fmt++; continue; }
        fmt++;
        int pad = 0;
        if (*fmt == '0') { fmt++; while (*fmt >= '0' && *fmt <= '9') { pad = pad * 10 + (*fmt - '0'); fmt++; } }
        else { while (*fmt >= '0' && *fmt <= '9') fmt++; }

        switch (*fmt) {
        case 'd': {
            s32 v = va_arg(ap, s32);
            if (v < 0) { out[pos++] = '-'; emit_num((u32)(-v), 10, pad, out, &pos); }
            else emit_num((u32)v, 10, pad, out, &pos);
            break;
        }
        case 'u': emit_num(va_arg(ap, u32), 10, pad, out, &pos); break;
        case 'x': emit_num(va_arg(ap, u32), 16, pad, out, &pos); break;
        case 'p': out[pos++] = '0'; out[pos++] = 'x';
                  emit_num(va_arg(ap, u32), 16, 8, out, &pos); break;
        case 'c': out[pos++] = (char)va_arg(ap, int); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            while (*s && pos < limit) out[pos++] = *s++;
            break;
        }
        case '%': out[pos++] = '%'; break;
        default:  out[pos++] = '%'; if (*fmt) out[pos++] = *fmt; break;
        }
        if (*fmt) fmt++;
    }

    out[pos] = 0;
    return pos;
}

void console_printf(const char *fmt, ...)
{
    char    out[512];
    va_list ap;

    va_start(ap, fmt);
    kvsprintf(out, (int)sizeof(out), fmt, ap);
    va_end(ap);

    console_puts(out);
}

int ksnprintf(char *out, int cap, const char *fmt, ...)
{
    va_list ap;
    int     n;

    va_start(ap, fmt);
    n = kvsprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}