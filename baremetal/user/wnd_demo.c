/* ============================================================
 * Stage2.2f1b 窗口合成验收 PE（真实 mingw-w64 PE32+）
 *
 * 与 Stage2.2c MSG.EXE 的关键区别：本程序所有坐标都是"窗口客户区
 * 相对坐标"（0,0 = 标题栏下方客户区左上角），并且【不】自己画桌面、
 * 外框和标题栏。内核在 pewindow=1 时把 FillRect/TextOut 重定向到按
 * 进程绑定的离屏表面，ReleaseDC 时由合成器统一加标题栏/边框贴到 wm
 * 桌面之上。
 *
 * 自动化：tools/wnd_comp_test.py 等 WND_READY 后截图，注入空格验证
 * 客户区内色块红<->绿变化且桌面任务栏仍可见，再按 q 验证退出交接。
 * ============================================================ */

typedef void *HANDLE;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long i64;

typedef struct { int left, top, right, bottom; } RECT;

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

#define WM_CHAR    0x0102
#define PM_REMOVE  0x0001

__declspec(dllimport) int GetMessageA(MSG *msg, void *hwnd,
                                      u32 minf, u32 maxf);
__declspec(dllimport) int PeekMessageA(MSG *msg, void *hwnd,
                                       u32 minf, u32 maxf, u32 remove);

#define RGB(r,g,b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
#define CLR_CLIENT RGB(242,245,248)
#define CLR_RED    RGB(210,52,52)
#define CLR_GREEN  RGB(46,170,90)
#define CLR_BLACK  RGB(20,24,28)
#define CLR_GRAY   RGB(90,100,110)

/* 客户区几何必须与 kernel64/wincomp.h 的 WINCOMP_CW/CH 一致 */
#define CW 560
#define CH 360
#define BOX_X 48
#define BOX_Y 96
#define BOX_S 96

static HANDLE g_dc;

static void rect(int l, int t, int r, int b, u32 color)
{
    RECT rc;
    u32 br;
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    br = CreateSolidBrush(color);
    FillRect(g_dc, &rc, br);
}

static void text(int x, int y, const char *s, u32 fg, u32 bg)
{
    SetTextColor(g_dc, fg);
    SetBkMode(g_dc, 2);
    SetBkColor(g_dc, bg);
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

static void render(int green, int count)
{
    char line[48];
    int k = 0;
    const char *p;

    g_dc = GetDC(0);

    /* 整客户区底色（覆盖上一帧） */
    rect(0, 0, CW, CH, CLR_CLIENT);

    text(24, 22, "Fhzfhos Stage2.2f1b - PE client surface",
         CLR_BLACK, CLR_CLIENT);
    text(24, 50, "coordinates are client-relative; compositor adds frame",
         CLR_GRAY, CLR_CLIENT);

    rect(BOX_X, BOX_Y, BOX_X + BOX_S, BOX_Y + BOX_S,
         green ? CLR_GREEN : CLR_RED);

    text(BOX_X, BOX_Y + BOX_S + 14,
         green ? "SPACE: green" : "SPACE: red",
         CLR_BLACK, CLR_CLIENT);

    p = "toggles: ";
    while (p[k]) { line[k] = p[k]; k++; }
    put_dec(line + k, count);
    text(24, 250, line, CLR_BLACK, CLR_CLIENT);

    text(24, CH - 30, "SPACE toggle, Q quit to WM desktop",
         CLR_GRAY, CLR_CLIENT);

    ReleaseDC(0, g_dc);   /* 触发内核合成 present */
}

void _start(void)
{
    MSG msg;
    int count = 0, green = 0;

    render(green, count);

    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { }
    puts_serial("WND_READY\n");

    for (;;) {
        if (!GetMessageA(&msg, 0, 0, 0))
            break;

        if (msg.message == WM_CHAR && msg.wParam == (u64)' ') {
            count++;
            green = !green;
            render(green, count);
            puts_serial("WND_KEY_OK\n");
        }

        if (msg.message == WM_CHAR &&
            (msg.wParam == (u64)'q' || msg.wParam == (u64)'Q')) {
            puts_serial("WND_EXIT\n");
            break;
        }
    }

    ExitProcess(0);
    for (;;) { }
}
