#ifndef FHOS_GFX_H
#define FHOS_GFX_H

#include "kernel.h"

/* 线性帧缓冲（Bochs VBE / QEMU std-vga）。
 * 仅在执行 gfx_init() 后可用；初始化会把显卡从 VGA 文本模式切到图形模式，
 * 此后 0xB8000 文本控制台不再可见（串口日志不受影响）。 */

#define GFX_W 1024
#define GFX_H 768

/* 0x00RRGGBB */
#define GFX_BLACK   0x00000000u
#define GFX_WHITE   0x00FFFFFFu
#define GFX_RED     0x00E03030u
#define GFX_GREEN   0x0030C050u
#define GFX_BLUE    0x003060E0u
#define GFX_YELLOW  0x00F0D040u
#define GFX_CYAN    0x0030D0D0u
#define GFX_GRAY    0x00808080u
#define GFX_DARK    0x00101820u
#define GFX_PANEL   0x00E8ECF1u
#define GFX_TRANSPARENT 0x80000000u  /* 仅用于文字背景：不铺底色 */

int  gfx_init(void);          /* 0=成功；负值=无可用 VBE 设备 */
int  gfx_ready(void);
u32  gfx_width(void);
u32  gfx_height(void);
u32  gfx_pitch(void);         /* 每行字节数 */

void gfx_clear(u32 color);
void gfx_pixel(s32 x, s32 y, u32 color);
u32  gfx_get_pixel(s32 x, s32 y);
void gfx_fill_rect(s32 x, s32 y, s32 w, s32 h, u32 color);
void gfx_frame_rect(s32 x, s32 y, s32 w, s32 h, u32 color);
void gfx_char(s32 x, s32 y, char ch, u32 fg, u32 bg);
void gfx_text(s32 x, s32 y, const char *s, u32 fg, u32 bg);
void gfx_test_screen(void);   /* 自检彩条 + 窗口 + 文字 */

/* Stage2.2f1：把内存表面（RGBX，pitch_bytes 为行字节跨度）合成到屏幕，
 * 按屏幕边界裁剪。目标写帧缓冲用 volatile，避免 MMIO 存储被优化。 */
void gfx_blit_pixels(s32 dx, s32 dy, const u32 *src,
                     s32 sw, s32 sh, u32 pitch_bytes);

#endif
