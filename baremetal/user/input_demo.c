/* ============================================================
 * Stage2.2b 用户态输入消息第一切片（真实 mingw-w64 PE32+）
 *
 * BOOT.CFG：gui=1 + mouse=0 + autorun=INPUT.EXE。
 * 内核 73 号 SYS_INPUT_POLL 把 IRQ1 键盘事件非阻塞拷贝到用户态
 * fhos_input_msg（24 字节）。本程序：
 *   1) 先画"等待空格"界面与红色状态块，打印 INPUT_READY；
 *   2) 轮询输入，每收到一次空格按下，状态块红<->绿翻转、
 *      计数 +1，并在串口打印 INPUT_KEY_OK；
 *   3) QEMU 脚本用 monitor `sendkey spc` 注入按键，靠串口标记 +
 *      截图色块做自动化验收。
 *
 * 这一刀只做键盘原始消息；鼠标命中、窗口对象与完整 Win32
 * GetMessage/DispatchMessage 留到后续阶段（需要窗口几何与合成）。
 * ============================================================ */

typedef void *HANDLE;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int BOOL;

typedef struct { int left, top, right, bottom; } RECT;

__declspec(dllimport) HANDLE GetStdHandle(u32 std);
__declspec(dllimport) int WriteFile(HANDLE h, const void *buf, u32 len,
                                    u32 *written, void *ov);
__declspec(dllimport) void ExitProcess(u32 code);
__declspec(dllimport) void Sleep(u32 ms);

__declspec(dllimport) HANDLE GetDC(HANDLE hwnd);
__declspec(dllimport) int ReleaseDC(HANDLE hwnd, HANDLE hdc);
__declspec(dllimport) u32 CreateSolidBrush(u32 colorref);
__declspec(dllimport) int FillRect(HANDLE hdc, const RECT *rc, u32 hbr);
__declspec(dllimport) u32 SetTextColor(HANDLE hdc, u32 color);
__declspec(dllimport) u32 SetBkColor(HANDLE hdc, u32 color);
__declspec(dllimport) int SetBkMode(HANDLE hdc, int mode);
__declspec(dllimport) int TextOutA(HANDLE hdc, int x, int y,
                                   const char *s, int cch);

/* 与内核 struct fhos_input_msg 完全一致（24 字节） */
struct input_msg {
    u32 type;   /* 1=按下 2=松开 */
    u32 key;    /* 可打印 ASCII */
    u32 sc;
    u32 flags;
    int x, y;
};

#define SYS_INPUT_POLL 73

/* int80 前两参 rdi/rsi，返回 rax：1=事件 0=空 -1=错 */
static long input_poll(struct input_msg *m)
{
    register u64 nr  __asm__("rax") = SYS_INPUT_POLL;
    register u64 arg0 __asm__("rdi") = (u64)m;
    register u64 arg1 __asm__("rsi") = sizeof(*m);
    long ret;
    __asm__ volatile("int $0x80"
                     : "=a"(nr)
                     : "a"(nr), "D"(arg0), "S"(arg1)
                     : "rdx", "rcx", "r8", "r9", "r10", "r11", "memory");
    ret = (long)nr;
    return ret;
}

#define RGB(r,g,b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
#define CLR_DESKTOP  RGB(58,110,165)
#define CLR_FRAME    RGB(210,210,210)
#define CLR_TITLE    RGB(20,60,120)
#define CLR_CLIENT   RGB(245,245,245)
#define CLR_RED      RGB(200,40,40)
#define CLR_GREEN    RGB(40,160,70)
#define CLR_WHITE    RGB(255,255,255)
#define CLR_BLACK    RGB(0,0,0)
#define TRANSPARENT  1

static HANDLE g_dc;

static void rect(int l, int t, int r, int b, u32 color)
{
    RECT rc;
    u32 br;
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    br = CreateSolidBrush(color);
    FillRect(g_dc, &rc, br);
}

static void text(int x, int y, const char *s, u32 fg, u32 bg, int transparent)
{
    SetTextColor(g_dc, fg);
    if (transparent)
        SetBkMode(g_dc, TRANSPARENT);
    else {
        SetBkMode(g_dc, 2);
        SetBkColor(g_dc, bg);
    }
    TextOutA(g_dc, x, y, s, 0);
}

static void puts_serial(const char *s)
{
    u32 n = 0, w = 0;
    HANDLE out = GetStdHandle((u32)-11);
    while (s[n]) n++;
    WriteFile(out, s, n, &w, 0);
}

static void put_dec(char *dst, int v)
{
    char tmp[12];
    int i = 0, j = 0;
    if (v == 0) { dst[0] = '0'; dst[1] = 0; return; }
    while (v > 0 && i < 11) { tmp[i++] = (char)('0' + v % 10); v /= 10; }
    while (i > 0) dst[j++] = tmp[--i];
    dst[j] = 0;
}

void _start(void)
{
    const int WX = 232, WY = 150, WW = 560, WH = 340;
    const int BOX_X = WX + 40, BOX_Y = WY + 150, BOX_S = 80;

    struct input_msg m;
    int count = 0;
    int green = 0;
    char line[48];

    g_dc = GetDC(0);

    rect(0, 0, 1024, 768, CLR_DESKTOP);
    rect(WX - 2, WY - 2, WX + WW + 2, WY + WH + 2, CLR_FRAME);
    rect(WX, WY, WX + WW, WY + 34, CLR_TITLE);
    rect(WX, WY + 34, WX + WW, WY + WH, CLR_CLIENT);

    text(WX + 12, WY + 9, "Fhzfhos Stage2.2b Input PE", CLR_WHITE, CLR_TITLE, 1);
    text(WX + 24, WY + 64, "Press SPACE to toggle the marker.",
         CLR_BLACK, CLR_CLIENT, 0);
    text(WX + 24, WY + 92, "syscall 73 INPUT_POLL -> keyboard events",
         CLR_BLACK, CLR_CLIENT, 0);

    /* 计数行先占位 */
    text(WX + 24, WY + 120, "count: 0", CLR_BLACK, CLR_CLIENT, 0);

    rect(BOX_X, BOX_Y, BOX_X + BOX_S, BOX_Y + BOX_S, CLR_RED);
    text(BOX_X, BOX_Y + BOX_S + 12, "waiting...", CLR_BLACK, CLR_CLIENT, 0);

    ReleaseDC(0, g_dc);
    puts_serial("INPUT_READY\n");

    for (;;) {
        long r = input_poll(&m);
        if (r == 1 && m.type == 1 && m.key == ' ') {
            count++;
            green = !green;

            g_dc = GetDC(0);
            /* 盖掉旧状态块与下方文字，重画 */
            rect(BOX_X - 4, BOX_Y - 4,
                 BOX_X + BOX_S + 4, BOX_Y + BOX_S + 40, CLR_CLIENT);
            rect(BOX_X, BOX_Y, BOX_X + BOX_S, BOX_Y + BOX_S,
                 green ? CLR_GREEN : CLR_RED);
            text(BOX_X, BOX_Y + BOX_S + 12,
                 green ? "SPACE DOWN" : "release/again",
                 CLR_BLACK, CLR_CLIENT, 0);

            /* 计数行：先用客户区色覆盖旧文本 */
            rect(WX + 20, WY + 116, WX + 320, WY + 142, CLR_CLIENT);
            line[0] = 0;
            {
                const char *p = "count: ";
                int k = 0;
                while (p[k]) { line[k] = p[k]; k++; }
                put_dec(line + k, count);
                while (line[k]) k++;
                line[k] = 0;
            }
            text(WX + 24, WY + 120, line, CLR_BLACK, CLR_CLIENT, 0);
            ReleaseDC(0, g_dc);

            puts_serial("INPUT_KEY_OK\n");
        }
        Sleep(20);
    }

    ExitProcess(0);
    for (;;) { }
}
