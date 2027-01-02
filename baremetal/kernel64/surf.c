/* surf.c - 纯内存离屏表面图元与 blit（Stage2.2f1）
 *
 * 与 gfx.c 的区别：gfx 直接写 MMIO 帧缓冲且只有"屏幕"一个目标；
 * surf 面向任意内存像素缓冲，带独立尺寸/跨度与裁剪，是窗口合成的
 * 后备表面。字体复用 font8x16 纯数据。 */
#include "surf.h"
#include "font8x16.h"

void surf_init(struct surf *s, u32 *buf, s32 w, s32 h, u32 pitch_bytes)
{
    if (!s) return;
    s->px = buf;
    s->w = w;
    s->h = h;
    s->pitch4 = pitch_bytes ? (pitch_bytes / 4u) : (u32)w;
}

void surf_pixel(struct surf *s, s32 x, s32 y, u32 color)
{
    if (!s || !s->px) return;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    s->px[(u32)y * s->pitch4 + (u32)x] = color;
}

u32 surf_get_pixel(const struct surf *s, s32 x, s32 y)
{
    if (!s || !s->px || x < 0 || y < 0 || x >= s->w || y >= s->h)
        return 0;
    return s->px[(u32)y * s->pitch4 + (u32)x];
}

void surf_clear(struct surf *s, u32 color)
{
    s32 y, x;
    if (!s || !s->px) return;
    for (y = 0; y < s->h; y++) {
        u32 *row = s->px + (u32)y * s->pitch4;
        for (x = 0; x < s->w; x++)
            row[x] = color;
    }
}

void surf_fill_rect(struct surf *s, s32 x, s32 y, s32 w, s32 h, u32 color)
{
    s32 ry, rx;
    s32 x0, y0, x1, y1;

    if (!s || !s->px || w <= 0 || h <= 0) return;

    /* 先把矩形与表面求交，再逐行写，避免逐像素判断（窗口拖动/重绘更省） */
    x0 = x < 0 ? 0 : x;
    y0 = y < 0 ? 0 : y;
    x1 = x + w;
    y1 = y + h;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return;

    for (ry = y0; ry < y1; ry++) {
        u32 *row = s->px + (u32)ry * s->pitch4;
        for (rx = x0; rx < x1; rx++)
            row[rx] = color;
    }
}

void surf_frame_rect(struct surf *s, s32 x, s32 y, s32 w, s32 h, u32 color)
{
    if (w <= 0 || h <= 0) return;
    surf_fill_rect(s, x, y, w, 1, color);
    surf_fill_rect(s, x, y + h - 1, w, 1, color);
    surf_fill_rect(s, x, y, 1, h, color);
    surf_fill_rect(s, x + w - 1, y, 1, h, color);
}

void surf_char(struct surf *s, s32 x, s32 y, char ch, u32 fg, u32 bg)
{
    const unsigned char *glyph;
    u32 row, col;
    u8 code = (u8)ch;

    if (!s || !s->px) return;
    if (code < FONT_FIRST || code > FONT_LAST) code = '?';
    glyph = font8x16[code - FONT_FIRST];

    for (row = 0; row < FONT_HEIGHT; row++) {
        u8 bits = glyph[row];
        s32 py = y + (s32)row;
        if (py < 0 || py >= s->h) continue;
        for (col = 0; col < FONT_WIDTH; col++) {
            s32 px = x + (s32)col;
            int on = (bits >> (7 - col)) & 1;
            u32 c;
            if (!on && bg == SURF_TRANSPARENT) continue;  /* 透明背景 */
            if (px < 0 || px >= s->w) continue;
            c = on ? fg : bg;
            s->px[(u32)py * s->pitch4 + (u32)px] = c;
        }
    }
}

void surf_text(struct surf *s, s32 x, s32 y, const char *text, u32 fg, u32 bg)
{
    s32 cx = x;
    if (!s || !text) return;
    while (*text) {
        if (*text == '\n') {
            cx = x;
            y += FONT_HEIGHT + 2;
        } else {
            surf_char(s, cx, y, *text, fg, bg);
            cx += FONT_WIDTH;
        }
        text++;
    }
}

void surf_blit_rect(struct surf *dst, s32 dx, s32 dy,
                    const struct surf *src,
                    s32 sx, s32 sy, s32 sw, s32 sh)
{
    s32 row, col;

    if (!dst || !dst->px || !src || !src->px) return;
    if (sw <= 0 || sh <= 0) return;

    /* 源子矩形先裁到 src 自身 */
    if (sx < 0) { sw += sx; dx -= sx; sx = 0; }
    if (sy < 0) { sh += sy; dy -= sy; sy = 0; }
    if (sx + sw > src->w) sw = src->w - sx;
    if (sy + sh > src->h) sh = src->h - sy;
    if (sw <= 0 || sh <= 0) return;

    /* 目标再裁到 dst；目标外的部分直接丢掉 */
    if (dx < 0) { s32 cut = -dx; sx += cut; sw -= cut; dx = 0; }
    if (dy < 0) { s32 cut = -dy; sy += cut; sh -= cut; dy = 0; }
    if (dx + sw > dst->w) sw = dst->w - dx;
    if (dy + sh > dst->h) sh = dst->h - dy;
    if (sw <= 0 || sh <= 0) return;

    for (row = 0; row < sh; row++) {
        u32 *drow = dst->px + (u32)(dy + row) * dst->pitch4 + (u32)dx;
        const u32 *srow = src->px + (u32)(sy + row) * src->pitch4 + (u32)sx;
        for (col = 0; col < sw; col++)
            drow[col] = srow[col];
    }
}

void surf_blit(struct surf *dst, s32 dx, s32 dy, const struct surf *src)
{
    if (!src) return;
    surf_blit_rect(dst, dx, dy, src, 0, 0, src->w, src->h);
}
