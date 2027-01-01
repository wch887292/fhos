/* ============================================================
 * Stage1.11 Win32 原生文件 API 验收程序（真实 mingw-w64 PE32+）
 *
 * 与 persist_demo.c 的区别：不经过 msvcrt stdio，直接调
 *   CreateFileA / WriteFile / ReadFile / CloseHandle
 * 这些 kernel32 导入在 Fhzfhos 里由 fhcrt 用户态实现承接（文件句柄
 * 复用 FFILE 缓冲，CloseHandle 时整文件落盘），标准输出句柄则走控制台。
 *
 * 首次：CREATE_ALWAYS 新建后多次 WriteFile，CloseHandle 落盘，重开读回；
 * 重启：OPEN_EXISTING 只读校验。结果标记经 WriteFile(stdout) 输出到 COM1。
 * ============================================================ */

typedef void *HANDLE;
typedef unsigned int u32;

__declspec(dllimport) HANDLE GetStdHandle(u32 std);
__declspec(dllimport) HANDLE CreateFileA(const char *name, u32 access, u32 share,
                                         void *sec, u32 disposition, u32 flags,
                                         void *tmpl);
__declspec(dllimport) int WriteFile(HANDLE h, const void *buf, u32 len,
                                    u32 *written, void *ov);
__declspec(dllimport) int ReadFile(HANDLE h, void *buf, u32 len,
                                   u32 *read, void *ov);
__declspec(dllimport) int CloseHandle(HANDLE h);
__declspec(dllimport) void ExitProcess(u32 code);

#define WF_NAME "W32TEST.TXT"
#define WF_SEG1 "W32-FILE-SEG1-0123456789\n"
#define WF_SEG2 "W32-FILE-SEG2-ABCDEFGHIJ\n"
#define WF_EXPECT WF_SEG1 WF_SEG2

#define WF_GENERIC_READ  0x80000000u
#define WF_GENERIC_WRITE 0x40000000u
#define WF_CREATE_ALWAYS 2u
#define WF_OPEN_EXISTING 3u
#define WF_INVALID       ((HANDLE)(unsigned long long)-1)

static int wf_eq(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

/* 结果标记走标准输出句柄（fhcrt 对小句柄走 SYS_FC_WRITE -> COM1） */
static void wf_puts(const char *s)
{
    u32 n = 0, written = 0;
    HANDLE out = GetStdHandle((u32)-11);   /* STD_OUTPUT_HANDLE */
    while (s[n]) n++;
    WriteFile(out, s, n, &written, 0);
}

/* 打开已存在文件并读满期望长度；返回读到的字节数，文件不存在返回 -1 */
static int wf_read_all(char *buf, u32 cap, u32 want)
{
    HANDLE h;
    u32 got = 0;

    h = CreateFileA(WF_NAME, WF_GENERIC_READ, 0, 0, WF_OPEN_EXISTING, 0, 0);
    if (h == WF_INVALID) return -1;

    while (got < want && got < cap) {
        u32 rd = 0;
        if (!ReadFile(h, buf + got, want - got, &rd, 0) || rd == 0)
            break;
        got += rd;
    }
    CloseHandle(h);
    return (int)got;
}

void _start(void)
{
    static char buf[160];
    const u32 total = (u32)(sizeof(WF_EXPECT) - 1);
    int n;

    /* 重启分支：文件已存在则只读校验 */
    n = wf_read_all(buf, sizeof(buf), total);
    if (n >= 0) {
        if ((u32)n == total && wf_eq(buf, WF_EXPECT, total))
            wf_puts("W32_REBOOT_OK");
        else
            wf_puts("W32_REBOOT_FAIL");
        ExitProcess(0);
        for (;;) { }
    }

    /* 首次分支：新建 + 两次 WriteFile（攒在句柄缓冲，Close 时落盘） */
    {
        HANDLE h = CreateFileA(WF_NAME, WF_GENERIC_WRITE, 0, 0,
                               WF_CREATE_ALWAYS, 0, 0);
        u32 written = 0;
        if (h == WF_INVALID) { wf_puts("W32_WRITE_FAIL open"); ExitProcess(1); }

        WriteFile(h, WF_SEG1, (u32)(sizeof(WF_SEG1) - 1), &written, 0);
        WriteFile(h, WF_SEG2, (u32)(sizeof(WF_SEG2) - 1), &written, 0);
        CloseHandle(h);
    }

    n = wf_read_all(buf, sizeof(buf), total);
    if ((u32)n == total && wf_eq(buf, WF_EXPECT, total))
        wf_puts("W32_WRITE_OK");
    else
        wf_puts("W32_WRITE_FAIL verify");

    ExitProcess(0);
    for (;;) { }
}
