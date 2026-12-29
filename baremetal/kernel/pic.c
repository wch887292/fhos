#include "kernel.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x10
#define ICW1_ICW4 0x01
#define ICW4_8086 0x01

/* 只开放：IRQ0 PIT、IRQ1 键盘、IRQ4 COM1；其余全部屏蔽，避免未知设备风暴 */
void pic_init(void)
{
    /* 保存原掩码（可选，此处不需要） */
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4); io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4); io_wait();

    outb(PIC1_DATA, 0x20); io_wait();   /* 主片向量基址 0x20 */
    outb(PIC2_DATA, 0x28); io_wait();   /* 从片向量基址 0x28 */

    outb(PIC1_DATA, 0x04); io_wait();   /* 从片接在 IRQ2 */
    outb(PIC2_DATA, 0x02); io_wait();

    outb(PIC1_DATA, ICW4_8086); io_wait();
    outb(PIC2_DATA, ICW4_8086); io_wait();

    /* 掩码：bit0=PIT, bit1=键盘, bit4=COM1 开放；从片全关 */
    outb(PIC1_DATA, 0xEC);
    outb(PIC2_DATA, 0xFF);
}

void pic_eoi(u8 irq)
{
    if (irq >= 8) outb(PIC2_CMD, 0x20);
    outb(PIC1_CMD, 0x20);
}