#ifndef FHOS_KEYBOARD_H
#define FHOS_KEYBOARD_H

#include "kernel.h"

/* Stage1.9：原始按键事件，供窗口管理器（wm.c）消费。
 * 与控制台用的 keyboard_getchar() 并存，互不干扰。 */
struct kbd_event {
    u8   sc;        /* 低位 scancode（已去掉 0x80 标志） */
    u8   pressed;   /* 1=按下，0=松开 */
    u8   shift;
    u8   ctrl;
    u8   alt;
    u8   ext;       /* Stage2.2e：1=该码带 0xE0 扩展前缀（方向键/Del 等） */
    char ch;        /* 可打印字符；功能键/修饰键为 0 */
};

void keyboard_init(void);
void keyboard_on_irq(void);
int  keyboard_getchar(void);
int  keyboard_poll_event(struct kbd_event *ev);   /* 1=取到事件，0=队列空 */

#endif
