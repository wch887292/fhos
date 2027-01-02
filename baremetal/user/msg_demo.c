/* ============================================================
 * Stage2.2c 最小消息循环验收（真实 mingw-w64 PE32+）
 *
 * 与 Stage2.2b 直接发 73 号系统调用不同，本程序走 Win32 形态 API：
 *   PeekMessageA / GetMessageA（由 fhcrt 导出，运行时 IAT 解析）。
 * GetMessageA 在无输入时阻塞在内核 74 号 SYS_INPUT_WAIT 上，按键后
 * 返回 WM_CHAR；收到空格翻转色块并打印 MSG_KEY_OK。
 *
 * 自动化：tools/msg_pe_test.py 等 MSG_READY 后延迟注入 sendkey spc，
 * 验证"阻塞等待 -> 按键唤醒 -> 画面变化"，并可重复。
 * ============================================================ */

typedef void *HANDLE;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long i64;

typedef struct { int left, top, right, bottom; } RECT;

/* 必须与 fhcrt.c 的 struct fhos_msg / Win64 MSG 布局一致（48 字节） */
typedef struct {
    void *hwnd;
    u32   message;
    u32   _pad;
    u64   wParam;
    i64   lParam;
    u32   time;
    struct { long x, y; } pt;
} MSG;

__declspec(dllimport) HANDLE GetStdHandle(u32 std);
__declspec(dllimport) int WriteFile(HANDLE h, const void *buf, u32 len,
                                    u32 *written, void *ov);
__declspec(dllimport) void ExitProcess(u32 code);

__declspec(dllimport) HANDLE GetDC(HANDLE hwnd);
__declspec(dllimport) int ReleaseDC(HANDLE hwnd, HANDLE hdc);
__declspec(dllimport) u32 CreateSolidBrush(u32 colorref);
__declspec(dllimport) int FillRect(HANDLE hdc, const RECT *rc, u32 hbr);
__declspec(dllimport) u32 SetTextColor(HANDLE hdc, u32 color);
__declspec(dllimport) u32 SetBkColor(HANDLE hdc, u32 color);
__declspec(dllimport) int SetBkMode(HANDLE hdc, int mode);
__declspec(dllimport) int TextOutA(HANDLE hdc, int x, int y,
                                   const char *s, int cch);

/* user32 消息（fhcrt 最小实现） */
#define WM_KEYDOWN 0x0100
#define WM_KEYUP   0x0101
#define WM_CHAR    0x0102
#define PM_REMOVE  0x0001

__declspec(dllimport) int GetMessageA(MSG *msg, void *hwnd,
                                      u32 minf, u32 maxf);
__declspec(dllimport) int PeekMessageA(MSG *msg, void *hwnd,
                                       u32 minf, u32 maxf, u32 remove);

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

    MSG msg;
    int count = 0, green = 0;
    char line[48];

    g_dc = GetDC(0);
    rect(0, 0, 1024, 768, CLR_DESKTOP);
    rect(WX - 2, WY - 2, WX + WW + 2, WY + WH + 2, CLR_FRAME);
    rect(WX, WY, WX + WW, WY + 34, CLR_TITLE);
    rect(WX, WY + 34, WX + WW, WY + WH, CLR_CLIENT);

    text(WX + 12, WY + 9, "Fhzfhos Stage2.2c Message PE", CLR_WHITE, CLR_TITLE, 1);
    text(WX + 24, WY + 64, "GetMessageA blocks until input...",
         CLR_BLACK, CLR_CLIENT, 0);
    text(WX + 24, WY + 92, "SPACE toggle, Q quit to desktop",
         CLR_BLACK, CLR_CLIENT, 0);
    text(WX + 24, WY + 120, "count: 0", CLR_BLACK, CLR_CLIENT, 0);

    rect(BOX_X, BOX_Y, BOX_X + BOX_S, BOX_Y + BOX_S, CLR_RED);
    text(BOX_X, BOX_Y + BOX_S + 12, "waiting...", CLR_BLACK, CLR_CLIENT, 0);
    ReleaseDC(0, g_dc);

    /* 排空启动前可能残留的按键，再报告就绪 */
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { }
    puts_serial("MSG_READY\n");

    for (;;) {
        if (!GetMessageA(&msg, 0, 0, 0))
            break;

        if (msg.message == WM_CHAR && msg.wParam == (u64)' ') {
            count++;
            green = !green;
            g_dc = GetDC(0);
            rect(BOX_X - 4, BOX_Y - 4,
                 BOX_X + BOX_S + 4, BOX_Y + BOX_S + 40, CLR_CLIENT);
            rect(BOX_X, BOX_Y, BOX_X + BOX_S, BOX_Y + BOX_S,
                 green ? CLR_GREEN : CLR_RED);
            text(BOX_X, BOX_Y + BOX_S + 12,
                 green ? "SPACE DOWN" : "again",
                 CLR_BLACK, CLR_CLIENT, 0);

            rect(WX + 20, WY + 116, WX + 320, WY + 142, CLR_CLIENT);
            {
                int k = 0;
                const char *p = "count: ";
                while (p[k]) { line[k] = p[k]; k++; }
                put_dec(line + k, count);
            }
            text(WX + 24, WY + 120, line, CLR_BLACK, CLR_CLIENT, 0);
            ReleaseDC(0, g_dc);

            puts_serial("MSG_KEY_OK\n");
        }

        /* Stage2.2d：q 退出 PE，交回内核桌面（验证进程回收 + WM 接管） */
        if (msg.message == WM_CHAR &&
            (msg.wParam == (u64)'q' || msg.wParam == (u64)'Q')) {
            puts_serial("MSG_EXIT\n");
            break;
        }
    }

    ExitProcess(0);
    for (;;) { }
}
