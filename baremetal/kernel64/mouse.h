#ifndef FHOS_MOUSE_H
#define FHOS_MOUSE_H

#include "kernel.h"

/* Stage1.9：PS/2 鼠标（8042 辅助端口 + IRQ12）
 * 驱动只维护状态，不画光标；光标与重绘归 wm.c。 */

int  mouse_init(void);           /* 0=成功；负值=8042 握手失败 */
int  mouse_ready(void);

void mouse_on_irq(void);         /* IRQ12 调用：吃 1 字节、凑满 3 字节包 */

void mouse_set_pos(s32 x, s32 y);
s32  mouse_x(void);
s32  mouse_y(void);
u32  mouse_buttons(void);        /* bit0 左 / bit1 右 / bit2 中 */
u32  mouse_event_count(void);    /* 累计完整包数 */
u32  mouse_move_count(void);     /* 累计位置变化次数 */

#endif
