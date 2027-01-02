#include "kernel.h"
#include "keyboard.h"

#define KBD_BUF_SIZE 64
#define KBD_EV_SIZE  32

static volatile char kbd_buf[KBD_BUF_SIZE];
static volatile u32  kbd_head = 0;
static volatile u32  kbd_tail = 0;
static int shift_down = 0;
static int caps_lock  = 0;
static int ctrl_down  = 0;
static int alt_down   = 0;
static int e0_prefix  = 0;   /* Stage2.2e：上一字节是 0xE0 扩展前缀 */

/* Stage1.9：给窗口管理器用的原始按键事件（含按下/松开） */
static volatile struct kbd_event kbd_ev[KBD_EV_SIZE];
static volatile u32  kbd_ev_head = 0;
static volatile u32  kbd_ev_tail = 0;

/* Scancode set 1 低位映射 */
static const char keymap_normal[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,  'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0,  '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
};

static const char keymap_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,  'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,  '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
};

static void kbd_push(char c)
{
    u32 next = (kbd_head + 1) % KBD_BUF_SIZE;
    if (next != kbd_tail) {
        kbd_buf[kbd_head] = c;
        kbd_head = next;
    }
}

static void kbd_push_event(u8 sc, int down, char ch, int ext)
{
    u32 next = (kbd_ev_head + 1) % KBD_EV_SIZE;
    if (next == kbd_ev_tail) return;          /* 满则丢弃新事件 */
    {
        volatile struct kbd_event *e = &kbd_ev[kbd_ev_head];
        e->sc      = sc;
        e->pressed = (u8)(down ? 1 : 0);
        e->shift   = (u8)(shift_down ? 1 : 0);
        e->ctrl    = (u8)(ctrl_down  ? 1 : 0);
        e->alt     = (u8)(alt_down   ? 1 : 0);
        e->ext     = (u8)(ext ? 1 : 0);
        e->ch      = ch;
    }
    kbd_ev_head = next;
}

/* 把 scancode 翻译成字符（不含控制键） */
static char kbd_translate(u8 sc)
{
    char c;
    if (sc >= 128) return 0;
    c = shift_down ? keymap_shift[sc] : keymap_normal[sc];
    if (c == 0) return 0;
    if (caps_lock && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    else if (caps_lock && c >= 'A' && c <= 'Z' && !shift_down) c = (char)(c - 'A' + 'a');
    return c;
}

void keyboard_on_irq(void)
{
    u8 raw = inb(0x60);          /* 同时完成控制器应答 */

    /* E0 是扩展键前缀（方向键/Delete/小键盘回车等），单独成字节，
     * 置位后等下一个扫描码并随事件带出，本字节不入队。 */
    if (raw == 0xE0) { e0_prefix = 1; return; }

    int ext  = e0_prefix;
    e0_prefix = 0;

    u8 sc = raw;
    int down = (sc & 0x80) ? 0 : 1;
    u8  code = (u8)(sc & 0x7F);
    char c = 0;

    /* 修饰键状态跟踪（按下与松开都要处理） */
    if (code == 0x2A || code == 0x36) { shift_down = down; kbd_push_event(code, down, 0, ext); return; }
    if (code == 0x1D)                 { ctrl_down  = down; kbd_push_event(code, down, 0, ext); return; }
    if (code == 0x38)                 { alt_down   = down; kbd_push_event(code, down, 0, ext); return; }
    if (code == 0x3A && down) { caps_lock = !caps_lock; kbd_push_event(code, down, 0, ext); return; }

    if (down) {
        c = kbd_translate(code);
        if (ext) {
            /* E0 扩展簇改变了部分扫描码含义：0x47..0x53 在普通表上是
             * 小键盘数字，但带 E0 时是 Home/方向/Delete 等编辑键，
             * 不能当成可打印字符，交给上层按 VK_KEYDOWN 处理。 */
            if (code >= 0x47 && code <= 0x53)
                c = 0;
            else if (code == 0x1C)
                c = '\n';   /* 小键盘回车 */
            else if (code == 0x35)
                c = '/';    /* 小键盘除号 */
        }
    }

    /* Stage1.9：所有键（含功能键、方向键、松开）都进事件队列，供 WM 使用 */
    kbd_push_event(code, down, c, ext);

    /* 控制台命令行只吃"按下 + 可打印字符"，保持原有行为不变 */
    if (down && c != 0) kbd_push(c);
}

int keyboard_getchar(void)
{
    if (kbd_tail == kbd_head) return -1;
    {
        char c = kbd_buf[kbd_tail];
        kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
        return (int)(u8)c;
    }
}

int keyboard_poll_event(struct kbd_event *ev)
{
    if (kbd_ev_tail == kbd_ev_head) return 0;
    if (ev) {
        ev->sc      = kbd_ev[kbd_ev_tail].sc;
        ev->pressed = kbd_ev[kbd_ev_tail].pressed;
        ev->shift   = kbd_ev[kbd_ev_tail].shift;
        ev->ctrl    = kbd_ev[kbd_ev_tail].ctrl;
        ev->alt     = kbd_ev[kbd_ev_tail].alt;
        ev->ext     = kbd_ev[kbd_ev_tail].ext;
        ev->ch      = kbd_ev[kbd_ev_tail].ch;
    }
    kbd_ev_tail = (kbd_ev_tail + 1) % KBD_EV_SIZE;
    return 1;
}

void keyboard_init(void)
{
    /* 清空输出缓冲，确保控制器就绪 */
    u32 guard = 0;
    while ((inb(0x64) & 0x01) && guard++ < 10000) inb(0x60);
    kbd_head = kbd_tail = 0;
    kbd_ev_head = kbd_ev_tail = 0;
}
