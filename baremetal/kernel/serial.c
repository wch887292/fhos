#include "kernel.h"

#define COM1 0x3F8

void serial_init(void)
{
    outb(COM1 + 1, 0x00);   /* 关中断 */
    outb(COM1 + 3, 0x80);   /* 打开 DLAB */
    outb(COM1 + 0, 0x01);   /* divisor 低 = 1 -> 115200 */
    outb(COM1 + 1, 0x00);   /* divisor 高 */
    outb(COM1 + 3, 0x03);   /* 8N1 */
    outb(COM1 + 2, 0xC7);   /* FIFO 开启、清空、14 字节阈值 */
    outb(COM1 + 4, 0x0B);   /* IRQs 使能，RTS/DSR 置位 */
}

static int tx_ready(void)
{
    return (inb(COM1 + 5) & 0x20) != 0;
}

void serial_putc(char c)
{
    u32 guard = 0;
    while (!tx_ready()) {
        if (++guard > 2000000u) return;   /* 串口不存在时不死等 */
    }
    outb(COM1, (u8)c);
}

void serial_puts(const char *s)
{
    while (*s) serial_putc(*s++);
}

int serial_rx_ready(void)
{
    return (inb(COM1 + 5) & 0x01) != 0;
}

u8 serial_read(void)
{
    while (!serial_rx_ready()) { }
    return inb(COM1);
}