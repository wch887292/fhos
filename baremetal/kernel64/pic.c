#include "kernel.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x10
#define ICW1_ICW4 0x01
#define ICW4_8086 0x01

/* 只开放：IRQ0 PIT、IRQ1 键盘、IRQ4 COM1、IRQ2 级联、IRQ12 PS/2 鼠标；
 * 其余全部屏蔽，避免未知设备风暴。
 * Stage1.9 踩过的坑：从片掩码原来写 0xFF，IRQ12 永远到不了 CPU，
 * 表现为"鼠标初始化成功、光标一动不动、没有任何鼠标日志"。 */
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

    /* 主片：bit0 PIT / bit1 键盘 / bit2 级联 / bit4 COM1 开放 -> 0xE8
     * 从片：bit4 = IRQ12 鼠标开放，其余仍屏蔽        -> 0xEF */
    outb(PIC1_DATA, 0xE8);
    outb(PIC2_DATA, 0xEF);
}

void pic_eoi(u8 irq)
{
    if (irq >= 8) outb(PIC2_CMD, 0x20);
    outb(PIC1_CMD, 0x20);
}