/* ============================================================
 * Stage2.2e 文本输入与虚拟键码验收（真实 mingw-w64 PE32+）
 *
 * 走 fhcrt 的 GetMessageA：可打印字符/WM_CHAR 打字，退格与回车是
 * 控制字符；方向键/Delete 是带 0xE0 前缀的 WM_KEYDOWN，wParam 为
 * 标准 VK（LEFT/RIGHT/DELETE...）。本程序实现一个单行编辑框：
 *   - 光标处插入、退格删左、Delete 删右、左右移动、Home/End；
 *   - 回车提交，经串口打印 EDIT_RESULT:<文本>；
 *   - Esc 退出。
 * 自动化 tools/edit_pe_test.py 用 sendkey 注入并校验提交内容。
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
__declspec(dllimport) int GetMessageA(MSG *msg, void *hwnd,
                                      u32 minf, u32 maxf);

#define WM_KEYDOWN 0x0100u
#define WM_CHAR    0x0102u
#define VK_LEFT    0x25u
#define VK_RIGHT   0x27u
#define VK_DELETE  0x2Eu
#define VK_HOME    0x24u
#define VK_END     0x23u

#define RGB(r,g,b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
#define CLR_DESKTOP RGB(58,110,165)
#define CLR_FRAME   RGB(210,210,210)
#define CLR_TITLE   RGB(20,60,120)
#define CLR_CLIENT  RGB(245,245,245)
#define CLR_EDITBG  RGB(255,255,255)
#define CLR_BORDER  RGB(150,160,170)
#define CLR_WHITE   RGB(255,255,255)
#define CLR_BLACK   RGB(0,0,0)
#define CLR_GRAY    RGB(90,100,110)
#define TRANSPARENT 1

#define MAXC 56
#define CHAR_W 8

static HANDLE g_dc;
static char buf[MAXC + 1];
static char last[MAXC + 1];
static int len = 0, cur = 0;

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
    if (transparent) SetBkMode(g_dc, TRANSPARENT);
    else { SetBkMode(g_dc, 2); SetBkColor(g_dc, bg); }
    TextOutA(g_dc, x, y, s, 0);
}

static void serial(const char *s)
{
    u32 n = 0, w = 0;
    HANDLE out = GetStdHandle((u32)-11);
    while (s[n]) n++;
    WriteFile(out, s, n, &w, 0);
}

static void serial_result(void)
{
    char line[MAXC + 32];
    int k = 0;
    const char *p = "EDIT_RESULT:";
    while (*p) line[k++] = *p++;
    {
        int i;
        for (i = 0; i < len && k < (int)sizeof(line) - 3; i++)
            line[k++] = buf[i];
    }
    line[k++] = '\n';
    line[k] = 0;
    serial(line);
    /* 重复一次，降低内核日志交错导致单次行被打断的影响 */
    serial(line);
}

/* ---- 单行编辑操作（ASCII，光标按字节） ---- */
static void ed_insert(char ch)
{
    int i;
    if (ch < 32 || len >= MAXC) return;
    for (i = len; i >= cur; i--) buf[i + 1] = buf[i]; /* 含结尾 NUL 右移 */
    buf[cur] = ch;
    cur++;
    len++;
}

static void ed_backspace(void)
{
    int i;
    if (cur <= 0) return;
    for (i = cur; i <= len; i++) buf[i - 1] = buf[i];
    cur--;
    len--;
}

static void ed_delete(void)
{
    int i;
    if (cur >= len) return;
    for (i = cur + 1; i <= len; i++) buf[i - 1] = buf[i];
    len--;
}

static void render(void)
{
    const int WX = 182, WY = 170, WW = 660, WH = 300;
    const int EX = WX + 28, EY = WY + 128, EW = WW - 56, EH = 46;
    int cx = EX + 10 + cur * CHAR_W;

    g_dc = GetDC(0);
    rect(0, 0, 1024, 768, CLR_DESKTOP);
    rect(WX - 2, WY - 2, WX + WW + 2, WY + WH + 2, CLR_FRAME);
    rect(WX, WY, WX + WW, WY + 34, CLR_TITLE);
    rect(WX, WY + 34, WX + WW, WY + WH, CLR_CLIENT);

    text(WX + 12, WY + 9, "Fhzfhos Stage2.2e Edit PE", CLR_WHITE, CLR_TITLE, 1);
    text(WX + 28, WY + 62, "Type: letters  Backspace/Delete  Left/Right  Enter=submit  Esc=quit",
         CLR_GRAY, CLR_CLIENT, 0);

    /* 编辑框：边框 + 白底 */
    rect(EX - 2, EY - 2, EX + EW + 2, EY + EH + 2, CLR_BORDER);
    rect(EX, EY, EX + EW, EY + EH, CLR_EDITBG);
    text(EX + 10, EY + 15, buf, CLR_BLACK, CLR_EDITBG, 0);

    /* 光标竖线（在文本之上） */
    rect(cx, EY + 10, cx + 2, EY + EH - 10, CLR_BLACK);

    /* 最近提交 */
    text(WX + 28, WY + 210, "last:", CLR_GRAY, CLR_CLIENT, 0);
    text(WX + 76, WY + 210, last, CLR_BLACK, CLR_CLIENT, 0);

    ReleaseDC(0, g_dc);
}

void _start(void)
{
    MSG msg;
    buf[0] = 0;
    last[0] = 0;

    render();
    serial("EDIT_READY\n");

    for (;;) {
        if (!GetMessageA(&msg, 0, 0, 0)) break;

        if (msg.message == WM_CHAR) {
            u32 ch = (u32)msg.wParam;
            if (ch == 27) { serial("EDIT_EXIT\n"); break; }       /* Esc */
            if (ch == '\r' || ch == '\n') {
                serial_result();
                {
                    int i;
                    for (i = 0; i <= len; i++) last[i] = buf[i];
                }
                len = 0; cur = 0; buf[0] = 0;
                render();
            } else if (ch == '\b') {
                ed_backspace();
                render();
            } else if (ch >= 32) {
                ed_insert((char)ch);
                render();
            }
        } else if (msg.message == WM_KEYDOWN) {
            u32 vk = (u32)msg.wParam;
            if (vk == VK_LEFT)       { if (cur > 0) cur--; render(); }
            else if (vk == VK_RIGHT) { if (cur < len) cur++; render(); }
            else if (vk == VK_HOME)  { cur = 0; render(); }
            else if (vk == VK_END)   { cur = len; render(); }
            else if (vk == VK_DELETE){ ed_delete(); render(); }
        }
    }

    ExitProcess(0);
    for (;;) { }
}
