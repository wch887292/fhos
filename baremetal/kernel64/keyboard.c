#include "kernel.h"

#define KBD_BUF_SIZE 64

static volatile char kbd_buf[KBD_BUF_SIZE];
static volatile u32  kbd_head = 0;
static volatile u32  kbd_tail = 0;
static int shift_down = 0;
static int caps_lock  = 0;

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

void keyboard_on_irq(void)
{
    u8 sc = inb(0x60);           /* 同时完成控制器应答 */

    if (sc == 0x2A || sc == 0x36) { shift_down = 1; return; }   /* LShift / RShift 按下 */
    if (sc == 0xAA || sc == 0xB6) { shift_down = 0; return; }   /* 松开 */
    if (sc == 0x3A) { caps_lock = !caps_lock; return; }         /* CapsLock */

    if (sc & 0x80) return;       /* 其余键的松开事件忽略 */
    if (sc >= 128) return;

    char c = shift_down ? keymap_shift[sc] : keymap_normal[sc];
    if (c == 0) return;

    /* 字母受 CapsLock 影响 */
    if (caps_lock && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    else if (caps_lock && c >= 'A' && c <= 'Z' && !shift_down) c = (char)(c - 'A' + 'a');

    kbd_push(c);
}

int keyboard_getchar(void)
{
    if (kbd_tail == kbd_head) return -1;
    char c = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
    return (int)(u8)c;
}

void keyboard_init(void)
{
    /* 清空输出缓冲，确保控制器就绪 */
    u32 guard = 0;
    while ((inb(0x64) & 0x01) && guard++ < 10000) inb(0x60);
    kbd_head = kbd_tail = 0;
}