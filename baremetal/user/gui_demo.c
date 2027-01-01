/* ============================================================
 * Stage2.2a PE 图形模式验收（真实 mingw-w64 PE32+）
 *
 * 这一步打通"GUI PE 与帧缓冲"：BOOT.CFG 设 gui=1 + autorun=GUI.EXE，
 * 内核在跑 PE 前先 modeset；本程序经 user32/gdi32 导入（内核 stub page
 * 承接 57-64 号 GDI 系统调用）在屏幕上画出一个仿窗口：
 *   桌面背景、窗口边框、深蓝标题栏、客户区文字、按钮与标识色块。
 *
 * 画完打印 GUI_DRAW_OK 并 Sleep 保活，QEMU 脚本 screendump 做像素校验
 * 后直接结束虚拟机。交互消息循环/内核桌面多窗口合成是下一阶段。
 * ============================================================ */

typedef void *HANDLE;
typedef unsigned int u32;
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

/* COLORREF = 0x00BBGGRR */
#define RGB(r,g,b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
#define CLR_DESKTOP  RGB(58,110,165)   /* 蓝灰桌面 */
#define CLR_FRAME    RGB(210,210,210)  /* 窗口亮边框 */
#define CLR_TITLE    RGB(20,60,120)    /* 深蓝标题栏（校验色块） */
#define CLR_CLIENT   RGB(245,245,245)  /* 客户区近白 */
#define CLR_BTN      RGB(225,225,225)  /* 按钮灰 */
#define CLR_RED      RGB(200,40,40)    /* 高辨识红色标识块 */
#define CLR_GREEN    RGB(40,160,70)    /* 高辨识绿色标识块 */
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
        SetBkMode(g_dc, 2 /*OPAQUE*/);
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

void _start(void)
{
    /* 1024x768 画布上居中的 560x380 窗口 */
    const int WX = 232, WY = 150, WW = 560, WH = 380;

    g_dc = GetDC(0);

    /* 桌面 */
    rect(0, 0, 1024, 768, CLR_DESKTOP);

    /* 窗口外框 + 标题栏 + 客户区 */
    rect(WX - 2, WY - 2, WX + WW + 2, WY + WH + 2, CLR_FRAME);
    rect(WX, WY, WX + WW, WY + 34, CLR_TITLE);
    rect(WX, WY + 34, WX + WW, WY + WH, CLR_CLIENT);

    /* 标题文字（透明背景压在深蓝栏上） */
    text(WX + 12, WY + 9, "Fhzfhos Stage2.2 GUI PE", CLR_WHITE, CLR_TITLE, 1);

    /* 客户区文字 */
    text(WX + 20, WY + 58, "Hello from a real mingw PE!", CLR_BLACK, CLR_CLIENT, 0);
    text(WX + 20, WY + 82, "GDI: FillRect / TextOutA via syscall 57-64",
         CLR_BLACK, CLR_CLIENT, 0);
    text(WX + 20, WY + 106, "user32 + gdi32 import stubs, no fhcrt draw loop.",
         CLR_BLACK, CLR_CLIENT, 0);

    /* 两个标识色块（宿主像素断言用） */
    rect(WX + 20, WY + 150, WX + 90, WY + 200, CLR_RED);
    rect(WX + 104, WY + 150, WX + 174, WY + 200, CLR_GREEN);
    text(WX + 20, WY + 208, "color markers", CLR_BLACK, CLR_CLIENT, 0);

    /* 按钮 */
    rect(WX + WW - 130, WY + WH - 46, WX + WW - 24, WY + WH - 14, CLR_BTN);
    text(WX + WW - 108, WY + WH - 38, "OK", CLR_BLACK, CLR_BTN, 0);

    ReleaseDC(0, g_dc);

    puts_serial("GUI_DRAW_OK\n");

    /* 保活：QEMU 脚本截图后直接断电；不进入退出，避免被桌面重绘覆盖 */
    for (;;) Sleep(1000);

    ExitProcess(0);
    for (;;) { }
}
