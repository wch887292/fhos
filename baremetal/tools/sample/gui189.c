/* Stage1.8.9 GUI 链路验证：普通 mingw 控制台程序直接调 user32/gdi32。
 *
 * 不创建窗口、不跑消息循环：Fhzfhos 这一阶段把 GetDC 拿到的 DC 直接
 * 接到内核线性帧缓冲，用来验证 PE 导入解析 -> win32 stub -> GDI 系统调用
 * -> gfx 画图元 -> 屏幕出像素 的完整链路。
 */
#include <windows.h>

static int my_len(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void text(HDC dc, int x, int y, const char *s, COLORREF fg, int transparent)
{
    SetTextColor(dc, fg);
    SetBkMode(dc, transparent ? TRANSPARENT : OPAQUE);
    TextOutA(dc, x, y, s, my_len(s));
}

int main(void)
{
    HDC dc = GetDC(NULL);

    RECT all    = {0, 0, 1024, 768};
    RECT title  = {0, 0, 1024, 44};
    RECT panel  = {120, 120, 904, 648};
    RECT ptitle = {121, 121, 903, 153};
    RECT btn1   = {160, 470, 340, 512};
    RECT btn2   = {360, 470, 540, 512};

    HBRUSH bg    = CreateSolidBrush(RGB(16, 24, 32));
    HBRUSH blue  = CreateSolidBrush(RGB(48, 96, 224));
    HBRUSH light = CreateSolidBrush(RGB(232, 236, 241));
    HBRUSH green = CreateSolidBrush(RGB(48, 192, 80));
    HBRUSH red   = CreateSolidBrush(RGB(224, 48, 48));

    FillRect(dc, &all, bg);
    FillRect(dc, &title, blue);
    text(dc, 16, 14, "Fhzfhos Stage1.8.9 - user32/gdi32 live",
         RGB(255, 255, 255), 1);

    FillRect(dc, &panel, light);
    FillRect(dc, &ptitle, blue);
    text(dc, 136, 129, "GUI189.EXE drawn through GDI calls",
         RGB(255, 255, 255), 1);

    text(dc, 150, 180, "GetDC / CreateSolidBrush / FillRect / TextOutA",
         RGB(32, 32, 32), 1);
    text(dc, 150, 208, "COLORREF 0x00BBGGRR is swapped to kernel RGB.",
         RGB(32, 32, 32), 1);
    text(dc, 150, 236, "Text background mode: TRANSPARENT and OPAQUE.",
         RGB(32, 32, 32), 1);

    /* 不透明背景文字：黄底黑字 */
    SetBkColor(dc, RGB(240, 208, 64));
    text(dc, 150, 280, "OPAQUE highlight line", RGB(0, 0, 0), 0);

    FillRect(dc, &btn1, green);
    text(dc, 196, 482, "OK", RGB(255, 255, 255), 1);
    FillRect(dc, &btn2, red);
    text(dc, 400, 482, "CANCEL", RGB(255, 255, 255), 1);

    text(dc, 150, 560, "Next: window manager, mouse and message loop.",
         RGB(60, 60, 60), 1);

    ReleaseDC(NULL, dc);
    return 0;
}
