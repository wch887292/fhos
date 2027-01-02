#ifndef FHOS_SURF_H
#define FHOS_SURF_H

#include "kernel.h"

/* ============================================================
 * Stage2.2f1：离屏像素表面（合成器地基）
 *
 * wm 桌面、未来每个 PE 窗口的客户区都先画在各自的 surf 内存里，
 * 再由合成器 blit 到线性帧缓冲。所有图元都是纯内存写入并按表面
 * 边界裁剪，不直接碰帧缓冲/端口，因此同一份代码可用于内核表面、
 * PE 客户区后备缓冲与（将来的）宿主侧工具。
 *
 * 像素格式与 gfx 一致：32bpp BGRX（0x00BBGGRR）。
 * ============================================================ */

/* 文字背景透明哨兵（与 gfx 的 GFX_TRANSPARENT 同值）；正常像素最高字节为 0。 */
#define SURF_TRANSPARENT 0x80000000u

struct surf {
    u32 *px;        /* 像素基址（调用方提供，可为物理直映地址） */
    s32  w, h;      /* 宽高（像素） */
    u32  pitch4;    /* 每行跨度，以 u32 计（pitch_bytes/4） */
};

void surf_init(struct surf *s, u32 *buf, s32 w, s32 h, u32 pitch_bytes);

void surf_clear(struct surf *s, u32 color);
void surf_pixel(struct surf *s, s32 x, s32 y, u32 color);
u32  surf_get_pixel(const struct surf *s, s32 x, s32 y);
void surf_fill_rect(struct surf *s, s32 x, s32 y, s32 w, s32 h, u32 color);
void surf_frame_rect(struct surf *s, s32 x, s32 y, s32 w, s32 h, u32 color);
void surf_char(struct surf *s, s32 x, s32 y, char ch, u32 fg, u32 bg);
void surf_text(struct surf *s, s32 x, s32 y, const char *text, u32 fg, u32 bg);

/* 把 src 整张 blit 到 dst 的 (dx,dy)，按 dst 边界裁剪。
 * 两个表面格式一致；不做缩放/alpha（后续合成阶段再加）。 */
void surf_blit(struct surf *dst, s32 dx, s32 dy, const struct surf *src);

/* 只 blit src 的子矩形 (sx,sy,sw,sh) */
void surf_blit_rect(struct surf *dst, s32 dx, s32 dy,
                    const struct surf *src,
                    s32 sx, s32 sy, s32 sw, s32 sh);

#endif /* FHOS_SURF_H */
