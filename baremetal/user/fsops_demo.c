/* ============================================================
 * Stage2.1 用户态命名空间 API 验收（真实 mingw-w64 PE32+）
 *
 * 验证 fhcrt 承接的 Win32 兼容层：
 *   CreateDirectoryA / RemoveDirectoryA / DeleteFileA /
 *   MoveFileA / SetCurrentDirectoryA / SetFilePointer / SetEndOfFile /
 *   GetLastError
 * 底层走 65-71 号 fs_* 系统调用，落 FAT32 数据盘。
 *
 * 首次启动：建目录/相对路径写文件/截断/改名/删除/删空目录，全部成功后
 *           写 DONE 标记并打印 FS_WRITE_OK（测试框架随即 SIGKILL 掉电）。
 * 二次启动：靠 DONE 进入掉电回读分支，校验截断内容、删除项与空目录
 *           在重新挂载后仍保持，打印 FS_REBOOT_OK。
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

__declspec(dllimport) int CreateDirectoryA(const char *path, void *sa);
__declspec(dllimport) int RemoveDirectoryA(const char *path);
__declspec(dllimport) int DeleteFileA(const char *path);
__declspec(dllimport) int MoveFileA(const char *oldp, const char *newp);
__declspec(dllimport) int SetCurrentDirectoryA(const char *path);
__declspec(dllimport) u32 SetFilePointer(HANDLE h, int dist, int *hi, u32 method);
__declspec(dllimport) int SetEndOfFile(HANDLE h);
__declspec(dllimport) u32 GetLastError(void);

#define GENERIC_READ   0x80000000u
#define GENERIC_WRITE  0x40000000u
#define CREATE_ALWAYS  2u
#define OPEN_EXISTING  3u
#define INVALID_H      ((HANDLE)(unsigned long long)-1)
#define FILE_BEGIN     0u
#define ERR_ALREADY_EXISTS 183u
#define ERR_FILE_NOT_FOUND 2u

static void fs_puts(const char *s)
{
    u32 n = 0, written = 0;
    HANDLE out = GetStdHandle((u32)-11);
    while (s[n]) n++;
    WriteFile(out, s, n, &written, 0);
}

static u32 fs_strlen(const char *s)
{
    u32 n = 0;
    while (s[n]) n++;
    return n;
}

/* 写整文件并关闭落盘；返回 0 成功 */
static int fs_write_whole(const char *name, const char *data, u32 len)
{
    HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
    u32 written = 0;
    if (h == INVALID_H) return -1;
    if (len && !WriteFile(h, data, len, &written, 0)) { CloseHandle(h); return -2; }
    CloseHandle(h);
    return (written == len) ? 0 : -3;
}

/* 文件是否存在（只读打开成功即存在） */
static int fs_exists(const char *name)
{
    HANDLE h = CreateFileA(name, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_H) return 0;
    CloseHandle(h);
    return 1;
}

/* 读满 want 字节，返回实读字节数；打不开返回 -1 */
static int fs_read(const char *name, char *buf, u32 want)
{
    HANDLE h;
    u32 got = 0;
    h = CreateFileA(name, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_H) return -1;
    while (got < want) {
        u32 rd = 0;
        if (!ReadFile(h, buf + got, want - got, &rd, 0) || rd == 0) break;
        got += rd;
    }
    CloseHandle(h);
    return (int)got;
}

static int fs_eq(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return 0;
    return 1;
}

static void fail(const char *where)
{
    fs_puts("FS_WRITE_FAIL ");
    fs_puts(where);
    fs_puts(" err=");
    /* 简单十进制输出错误码 */
    {
        char db[12];
        u32 v = GetLastError();
        int i = 0;
        if (v == 0) { fs_puts("0"); }
        else {
            char tmp[12]; int j = 0;
            while (v) { tmp[j++] = (char)('0' + v % 10); v /= 10; }
            while (j) db[i++] = tmp[--j];
            db[i] = 0;
            fs_puts(db);
        }
    }
    fs_puts("\n");
    ExitProcess(1);
    for (;;) { }
}

void _start(void)
{
    static char buf[32];

    /* 重启分支：DONE 已在上电前落盘 */
    if (fs_exists("OPSDIR/DONE")) {
        int n;

        if (!SetCurrentDirectoryA("OPSDIR")) { fs_puts("FS_REBOOT_FAIL chdir\n"); ExitProcess(1); }

        /* 截断 + 改名后的内容应为前 5 字节 "01234" */
        n = fs_read("G.TXT", buf, 8);
        if (n != 5 || !fs_eq(buf, "01234", 5)) {
            fs_puts("FS_REBOOT_FAIL content\n");
            ExitProcess(1);
        }

        /* DEL.ME 已删除，不应复活 */
        if (fs_exists("DEL.ME")) { fs_puts("FS_REBOOT_FAIL unlink-resurrect\n"); ExitProcess(1); }

        /* EMPTY 已删，再删应报 FILE_NOT_FOUND */
        if (RemoveDirectoryA("EMPTY")) { fs_puts("FS_REBOOT_FAIL rmdir-resurrect\n"); ExitProcess(1); }
        if (GetLastError() != ERR_FILE_NOT_FOUND) {
            fs_puts("FS_REBOOT_FAIL rmdir-err\n");
            ExitProcess(1);
        }

        fs_puts("FS_REBOOT_OK\n");
        ExitProcess(0);
        for (;;) { }
    }

    /* ---------- 首次分支 ---------- */

    /* 1. 建目录；重复创建必须得到 ERROR_ALREADY_EXISTS */
    if (!CreateDirectoryA("OPSDIR", 0)) fail("mkdir");
    if (CreateDirectoryA("OPSDIR", 0)) fail("mkdir-dup-should-fail");
    if (GetLastError() != ERR_ALREADY_EXISTS) fail("mkdir-dup-errcode");

    /* 2. 建空子目录，稍后删 */
    if (!CreateDirectoryA("OPSDIR/EMPTY", 0)) fail("mkdir-empty");

    /* 3. 切进目录，后续全用相对名 */
    if (!SetCurrentDirectoryA("OPSDIR")) fail("chdir");

    /* 4. 写 16 字节并关闭落盘 */
    if (fs_write_whole("F.TXT", "0123456789ABCDEF", 16) != 0) fail("write");

    /* 5. 只读重开 -> 定位到 5 -> 截断；只读关闭不能把旧缓冲写回 */
    {
        HANDLE h = CreateFileA("F.TXT", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0);
        if (h == INVALID_H) fail("reopen-trunc");
        if (SetFilePointer(h, 5, 0, FILE_BEGIN) == 0xFFFFFFFFu) { CloseHandle(h); fail("seek"); }
        if (!SetEndOfFile(h)) { CloseHandle(h); fail("truncate"); }
        CloseHandle(h);
    }

    /* 6. 改名 F.TXT -> G.TXT（同目录 rename） */
    if (!MoveFileA("F.TXT", "G.TXT")) fail("rename");

    /* 7. 建一个文件再删除 */
    if (fs_write_whole("DEL.ME", "delete-me", 9) != 0) fail("write-del");
    if (!DeleteFileA("DEL.ME")) fail("unlink");

    /* 8. 删空目录 */
    if (!RemoveDirectoryA("EMPTY")) fail("rmdir-empty");

    /* 9. 全部成功，写 DONE 掉电标记（关闭即落盘） */
    if (fs_write_whole("DONE", "1", 1) != 0) fail("done");

    (void)fs_strlen;
    fs_puts("FS_WRITE_OK\n");
    ExitProcess(0);
    for (;;) { }
}
