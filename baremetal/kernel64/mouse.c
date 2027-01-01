/* ============================================================
 * Fhzfhos Stage1.9：PS/2 鼠标驱动（8042 辅助端口 + IRQ12）
 *
 * 硬件路径：
 *   8042 控制器命令 0xA8 使能辅助端口
 *   读配置字节（0x20），置 IRQ12 使能位（bit1），清时钟禁用位（bit5）
 *   写回配置字节（0x60）
 *   向辅助端口发 0xF6（默认参数）、0xF4（使能上报）
 *
 * 数据格式：3 字节包
 *   b0: bit0 左键 / bit1 右键 / bit2 中键 / bit3 固定为 1（用作同步位）
 *       bit4 X 符号 / bit5 Y 符号
 *   b1: X 位移（低 8 位）
 *   b2: Y 位移（低 8 位，正数表示向上，屏幕坐标要取反）
 *
 * 本驱动只维护"当前状态"（坐标 + 按键），不自己画光标；
 * 光标与重绘由 wm.c 统一负责，避免两处同时写帧缓冲。
 * ============================================================ */

#include "kernel.h"
#include "mouse.h"
#include "gfx.h"

#define PS2_DATA   0x60
#define PS2_STATUS 0x64
#define PS2_CMD    0x64

#define PS2_ST_INPUT_FULL  0x02   /* 输入缓冲满：不能写 */
#define PS2_ST_OUTPUT_FULL 0x01   /* 输出缓冲有数据：可以读 */

static volatile s32 mouse_pos_x = GFX_W / 2;
static volatile s32 mouse_pos_y = GFX_H / 2;
static volatile u32 mouse_btn   = 0;
static volatile u32 mouse_events = 0;     /* 累计收到的完整包数 */
static volatile u32 mouse_moves  = 0;     /* 累计位置变化次数 */

static int  mouse_ok = 0;
static u8   pkt[3];
static u32  pkt_pos = 0;

/* ---------- 8042 握手 ---------- */

static int ps2_wait_write(void)
{
    u32 guard = 0;
    while ((inb(PS2_STATUS) & PS2_ST_INPUT_FULL) && guard++ < 100000) io_wait();
    return (guard < 100000) ? 0 : -1;
}

static int ps2_wait_read(void)
{
    u32 guard = 0;
    while (!(inb(PS2_STATUS) & PS2_ST_OUTPUT_FULL) && guard++ < 100000) io_wait();
    return (guard < 100000) ? 0 : -1;
}

static int ps2_cmd(u8 cmd)
{
    if (ps2_wait_write() < 0) return -1;
    outb(PS2_CMD, cmd);
    return 0;
}

static int ps2_cmd_arg(u8 cmd, u8 arg)
{
    if (ps2_cmd(cmd) < 0) return -1;
    if (ps2_wait_write() < 0) return -1;
    outb(PS2_DATA, arg);
    return 0;
}

static int mouse_cmd(u8 cmd)
{
    if (ps2_cmd(0xD4) < 0) return -1;      /* 下一字节发往辅助端口 */
    if (ps2_wait_write() < 0) return -1;
    outb(PS2_DATA, cmd);
    if (ps2_wait_read() < 0) return -1;
    return (inb(PS2_DATA) == 0xFA) ? 0 : -1;   /* 期望 ACK */
}

/* ---------- 初始化 ---------- */

int mouse_init(void)
{
    u8 cfg;

    mouse_ok = 0;
    pkt_pos = 0;
    mouse_btn = 0;
    mouse_pos_x = GFX_W / 2;
    mouse_pos_y = GFX_H / 2;

    /* 1. 使能辅助端口（忽略失败：某些固件已经打开） */
    ps2_cmd(0xA8);

    /* 2. 读配置字节，打开 IRQ12、打开鼠标时钟 */
    if (ps2_cmd(0x20) < 0) return -1;
    if (ps2_wait_read() < 0) return -2;
    cfg = inb(PS2_DATA);

    cfg |=  0x02;          /* IRQ12 使能 */
    cfg &= (u8)~0x20;      /* 清"禁用鼠标时钟"位 */

    if (ps2_cmd_arg(0x60, cfg) < 0) return -3;

    /* 3. 让鼠标进入默认参数并开始上报 */
    if (mouse_cmd(0xF6) < 0) return -4;
    if (mouse_cmd(0xF4) < 0) return -5;

    /* 4. 清掉残留字节，避免首个包从中间开始 */
    {
        u32 guard = 0;
        while ((inb(PS2_STATUS) & PS2_ST_OUTPUT_FULL) && guard++ < 128) inb(PS2_DATA);
    }

    mouse_ok = 1;
    return 0;
}

int mouse_ready(void) { return mouse_ok; }

/* ---------- IRQ12 中断处理 ---------- */

void mouse_on_irq(void)
{
    u8 b;

    /* 同时完成控制器应答：必须读走数据，否则 IRQ12 会一直挂起 */
    b = inb(PS2_DATA);

    /* 同步位检查：b0 的 bit3 必须为 1，否则说明包错位，丢弃重来 */
    if (pkt_pos == 0 && !(b & 0x08)) return;

    pkt[pkt_pos++] = b;
    if (pkt_pos < 3) return;
    pkt_pos = 0;

    {
        u8 b0 = pkt[0], b1 = pkt[1], b2 = pkt[2];
        s32 dx, dy;
        s32 nx, ny;
        u32 btn;

        if (!(b0 & 0x08)) return;             /* 包尾再校验一次 */

        dx = (s32)b1 - ((s32)(b0 << 4) & 0x100);
        dy = (s32)b2 - ((s32)(b0 << 3) & 0x100);

        nx = mouse_pos_x + dx;
        ny = mouse_pos_y - dy;                /* PS/2 的 Y 向上为正 */

        /* 图形模式尚未打开时 gfx_width() 返回 0，直接拿出来做上界会把
         * 光标永久钳死在 (0,0)，这里用编译期尺寸兜底。 */
        {
            s32 lim_x = (gfx_ready() && gfx_width())  ? (s32)gfx_width()  - 1 : (GFX_W - 1);
            s32 lim_y = (gfx_ready() && gfx_height()) ? (s32)gfx_height() - 1 : (GFX_H - 1);
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx > lim_x) nx = lim_x;
            if (ny > lim_y) ny = lim_y;
        }

        if (nx != mouse_pos_x || ny != mouse_pos_y) mouse_moves++;

        mouse_pos_x = nx;
        mouse_pos_y = ny;

        btn = (u32)(b0 & 0x07);
        if (btn != mouse_btn) mouse_btn = btn;

        mouse_events++;
    }
}

/* ---------- 状态查询 ---------- */

/* Stage1.9：允许 WM 在图形模式就绪后把光标放到屏幕中心 */
void mouse_set_pos(s32 x, s32 y)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    mouse_pos_x = x;
    mouse_pos_y = y;
}

s32 mouse_x(void) { return mouse_pos_x; }
s32 mouse_y(void) { return mouse_pos_y; }
u32 mouse_buttons(void) { return mouse_btn; }
u32 mouse_event_count(void) { return mouse_events; }
u32 mouse_move_count(void) { return mouse_moves; }
