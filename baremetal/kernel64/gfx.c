/* gfx.c - 线性帧缓冲图形核心（Bochs VBE / QEMU std-vga）
 *
 * 设计边界（Stage1.8.8）：
 *  - 不碰 16 位引导链，直接在长模式内核用 Bochs VBE 寄存器 modeset；
 *  - 帧缓冲来自 VGA PCI BAR0，identity 映射后按 32bpp BGRX 直接写；
 *  - 只提供像素/矩形/文字等基础图元，窗口管理与 user32/gdi32 封装在后续阶段。
 */
#include "gfx.h"
#include "pci.h"
#include "font8x16.h"

/* Bochs VBE 扩展端口与寄存器索引 */
#define VBE_PORT_INDEX   0x01CE
#define VBE_PORT_DATA    0x01CF

#define VBE_INDEX_ID         0x00
#define VBE_INDEX_XRES       0x01
#define VBE_INDEX_YRES       0x02
#define VBE_INDEX_BPP        0x03
#define VBE_INDEX_ENABLE     0x04
#define VBE_INDEX_BANK       0x05
#define VBE_INDEX_VIRT_WIDTH 0x06
#define VBE_INDEX_VIRT_HEIGHT 0x07
#define VBE_INDEX_X_OFFSET   0x08
#define VBE_INDEX_Y_OFFSET   0x09

#define VBE_DISABLED     0x00
#define VBE_ENABLED      0x01
#define VBE_LFB_ENABLED  0x40
#define VBE_NOCLEAR_MEM  0x80

#define GFX_MAP_BYTES    (16u * 1024u * 1024u)  /* QEMU std-vga BAR0 约 16MB */

static volatile u32 *g_fb;
static u32 g_width;
static u32 g_height;
static u32 g_pitch;       /* 字节/行 */
static u32 g_bpp;
static int g_ready;

static void vbe_write(u16 index, u16 value)
{
    outw(VBE_PORT_INDEX, index);
    outw(VBE_PORT_DATA, value);
}

static u16 vbe_read(u16 index)
{
    outw(VBE_PORT_INDEX, index);
    return inw(VBE_PORT_DATA);
}

static void gfx_log(const char *s)
{
    serial_puts(s);
}

int gfx_init(void)
{
    u8 bus = 0, dev = 0, func = 0;
    u64 bar0;
    u16 id;
    char msg[96];

    if (g_ready) return 0;

    if (pci_find_vga(&bus, &dev, &func) != 0) {
        gfx_log("gfx: no PCI display controller (class 0x03)\r\n");
        return -1;
    }
    pci_enable_device(bus, dev, func);

    bar0 = pci_bar_mmio(bus, dev, func, 0);
    if (bar0 == 0) {
        gfx_log("gfx: VGA BAR0 is not MMIO\r\n");
        return -2;
    }

    id = vbe_read(VBE_INDEX_ID);
    /* Bochs ID 高 4 位为 0xB（如 0xB0C5）；QEMU std-vga 同样实现该接口。 */
    if ((id & 0xFFF0) != 0xB0C0) {
        ksnprintf(msg, sizeof(msg), "gfx: Bochs VBE not detected, id=0x%04x\r\n", id);
        gfx_log(msg);
        return -3;
    }

    if (paging_map_mmio(bar0, GFX_MAP_BYTES) != 0) {
        gfx_log("gfx: failed to map framebuffer BAR\r\n");
        return -4;
    }
    g_fb = (volatile u32 *)(u64)bar0;

    /* 标准 modeset 序列：先禁用，再填时序，最后使能 LFB。 */
    vbe_write(VBE_INDEX_ENABLE, VBE_DISABLED);
    vbe_write(VBE_INDEX_XRES, GFX_W);
    vbe_write(VBE_INDEX_YRES, GFX_H);
    vbe_write(VBE_INDEX_BPP, 32);
    vbe_write(VBE_INDEX_VIRT_WIDTH, GFX_W);
    vbe_write(VBE_INDEX_VIRT_HEIGHT, GFX_H);
    vbe_write(VBE_INDEX_X_OFFSET, 0);
    vbe_write(VBE_INDEX_Y_OFFSET, 0);
    vbe_write(VBE_INDEX_BANK, 0);
    vbe_write(VBE_INDEX_ENABLE,
              VBE_ENABLED | VBE_LFB_ENABLED | VBE_NOCLEAR_MEM);

    g_width  = GFX_W;
    g_height = GFX_H;
    g_bpp    = 32;
    g_pitch  = GFX_W * (g_bpp / 8);
    g_ready  = 1;

    ksnprintf(msg, sizeof(msg),
              "gfx: %ux%u@%u pitch=%u fb=0x%x vbe=0x%04x\r\n",
              g_width, g_height, g_bpp, g_pitch, (u32)bar0, id);
    gfx_log(msg);

    gfx_clear(GFX_DARK);
    return 0;
}

int gfx_ready(void) { return g_ready; }
u32 gfx_width(void)  { return g_width; }
u32 gfx_height(void) { return g_height; }
u32 gfx_pitch(void)  { return g_pitch; }

void gfx_pixel(s32 x, s32 y, u32 color)
{
    if (!g_ready) return;
    if (x < 0 || y < 0 || (u32)x >= g_width || (u32)y >= g_height) return;
    /* 32bpp：pitch 以字节计，直接按 u32 像素索引（pitch/4）。 */
    g_fb[(u32)y * (g_pitch / 4) + (u32)x] = color;
}

u32 gfx_get_pixel(s32 x, s32 y)
{
    if (!g_ready || x < 0 || y < 0 ||
        (u32)x >= g_width || (u32)y >= g_height)
        return 0;
    return g_fb[(u32)y * (g_pitch / 4) + (u32)x];
}

void gfx_clear(u32 color)
{
    u32 x, y;
    if (!g_ready) return;
    for (y = 0; y < g_height; y++) {
        volatile u32 *row = g_fb + y * (g_pitch / 4);
        for (x = 0; x < g_width; x++)
            row[x] = color;
    }
}

void gfx_fill_rect(s32 x, s32 y, s32 w, s32 h, u32 color)
{
    s32 ry, rx;
    if (!g_ready || w <= 0 || h <= 0) return;
    for (ry = 0; ry < h; ry++) {
        s32 py = y + ry;
        if (py < 0 || (u32)py >= g_height) continue;
        for (rx = 0; rx < w; rx++) {
            s32 px = x + rx;
            if (px < 0 || (u32)px >= g_width) continue;
            g_fb[(u32)py * (g_pitch / 4) + (u32)px] = color;
        }
    }
}

void gfx_frame_rect(s32 x, s32 y, s32 w, s32 h, u32 color)
{
    if (w <= 0 || h <= 0) return;
    gfx_fill_rect(x, y, w, 1, color);
    gfx_fill_rect(x, y + h - 1, w, 1, color);
    gfx_fill_rect(x, y, 1, h, color);
    gfx_fill_rect(x + w - 1, y, 1, h, color);
}

void gfx_char(s32 x, s32 y, char ch, u32 fg, u32 bg)
{
    const unsigned char *glyph;
    u32 row, col;
    u8 code = (u8)ch;

    if (!g_ready) return;
    if (code < FONT_FIRST || code > FONT_LAST) code = '?';
    glyph = font8x16[code - FONT_FIRST];

    for (row = 0; row < FONT_HEIGHT; row++) {
        u8 bits = glyph[row];
        s32 py = y + (s32)row;
        if (py < 0 || (u32)py >= g_height) continue;
        for (col = 0; col < FONT_WIDTH; col++) {
            s32 px = x + (s32)col;
            u32 c;
            int on = (bits >> (7 - col)) & 1;
            if (!on && bg == GFX_TRANSPARENT) continue;
            if (px < 0 || (u32)px >= g_width) continue;
            c = on ? fg : bg;
            g_fb[(u32)py * (g_pitch / 4) + (u32)px] = c;
        }
    }
}

void gfx_text(s32 x, s32 y, const char *s, u32 fg, u32 bg)
{
    s32 cx = x;
    if (!g_ready || !s) return;
    while (*s) {
        if (*s == '\n') {
            cx = x;
            y += FONT_HEIGHT + 2;
        } else {
            gfx_char(cx, y, *s, fg, bg);
            cx += FONT_WIDTH;
        }
        s++;
    }
}

void gfx_blit_pixels(s32 dx, s32 dy, const u32 *src,
                     s32 sw, s32 sh, u32 pitch_bytes)
{
    s32 row, col;
    u32 pitch4;

    if (!g_ready || !g_fb || !src || sw <= 0 || sh <= 0) return;
    pitch4 = pitch_bytes ? (pitch_bytes / 4u) : (u32)sw;

    /* 源矩形按目标屏幕裁剪（dx/dy 可能为负或部分越界） */
    if (dx < 0) { s32 cut = -dx; src += cut; sw -= cut; dx = 0; }
    if (dy < 0) { s32 cut = -dy; src += (u32)cut * pitch4; sh -= cut; dy = 0; }
    if (dx + sw > (s32)g_width)  sw = (s32)g_width - dx;
    if (dy + sh > (s32)g_height) sh = (s32)g_height - dy;
    if (sw <= 0 || sh <= 0) return;

    for (row = 0; row < sh; row++) {
        volatile u32 *drow = g_fb + (u32)(dy + row) * (g_pitch / 4u) + (u32)dx;
        const u32 *srow = src + (u32)row * pitch4;
        for (col = 0; col < sw; col++)
            drow[col] = srow[col];
    }
}

void gfx_test_screen(void)
{
    static const u32 bars[] = {
        GFX_RED, GFX_GREEN, GFX_BLUE, GFX_YELLOW,
        GFX_CYAN, GFX_WHITE, GFX_GRAY
    };
    char line[96];
    u32 i, bw;

    if (!g_ready) return;

    gfx_clear(GFX_DARK);

    /* 顶部标题栏 */
    gfx_fill_rect(0, 0, (s32)g_width, 44, GFX_BLUE);
    gfx_text(16, 14, "Fhzfhos Stage1.8.8 - Linear Framebuffer",
             GFX_WHITE, GFX_BLUE);

    /* 彩条 */
    bw = g_width / (sizeof(bars) / sizeof(bars[0]));
    for (i = 0; i < sizeof(bars) / sizeof(bars[0]); i++)
        gfx_fill_rect((s32)(i * bw), 64, (s32)bw, 72, bars[i]);

    /* 窗口面板 */
    gfx_fill_rect(120, 180, 784, 420, GFX_PANEL);
    gfx_frame_rect(120, 180, 784, 420, GFX_BLACK);
    gfx_fill_rect(121, 181, 782, 32, GFX_BLUE);
    gfx_text(136, 189, "gfx demo window", GFX_WHITE, GFX_BLUE);

    gfx_text(144, 232, "pixel / rect / frame / 8x16 font are live.",
             0x00202020, GFX_PANEL);
    gfx_text(144, 258, "Bochs VBE 1024x768x32 linear framebuffer.",
             0x00202020, GFX_PANEL);

    ksnprintf(line, sizeof(line), "resolution: %ux%u   pitch: %u bytes",
              g_width, g_height, g_pitch);
    gfx_text(144, 300, line, GFX_BLUE, GFX_PANEL);

    /* 几个实心控件块 */
    gfx_fill_rect(144, 340, 180, 40, GFX_GREEN);
    gfx_text(160, 352, "BUTTON OK", GFX_WHITE, GFX_GREEN);
    gfx_fill_rect(340, 340, 180, 40, GFX_RED);
    gfx_text(356, 352, "CANCEL", GFX_WHITE, GFX_RED);
    gfx_frame_rect(540, 340, 180, 40, GFX_GRAY);
    gfx_text(560, 352, "disabled", GFX_GRAY, GFX_PANEL);

    gfx_text(144, 420, "Next: user32/gdi32 calls draw onto this surface,",
             0x00202020, GFX_PANEL);
    gfx_text(144, 446, "then Stage1.9 window manager and input.",
             0x00202020, GFX_PANEL);

    gfx_text(144, 540, "Fhzfhos>", 0x00101010, GFX_PANEL);
}
