/* ============================================================
 * Stage1.8.3 验收程序：一个真正的 Windows PE32+ 可执行文件
 *
 * 用 mingw-w64 交叉编译，导入 kernel32.dll 的
 *   GetStdHandle / WriteFile / GetTickCount64 / CloseHandle / ExitProcess
 * 链接基址设成 Fhzfhos 的用户映像基址 0x8000000000，因此不需要重定位。
 *
 * 它没有任何 Fhzfhos 私有 syscall：只调 Windows API。
 * Fhzfhos 装载它时会解析导入表、把 IAT 指向用户态 stub 页，
 * stub 再把 Windows 调用约定翻译成 Fhzfhos syscall。
 * ============================================================ */

typedef void        *HANDLE;
typedef unsigned long DWORD;
typedef unsigned long long DWORD64;
typedef int          BOOL;

__declspec(dllimport) HANDLE  __stdcall GetStdHandle(DWORD n);
__declspec(dllimport) BOOL    __stdcall WriteFile(HANDLE h, const void *buf, DWORD len, DWORD *written, void *ov);
__declspec(dllimport) DWORD64 __stdcall GetTickCount64(void);
__declspec(dllimport) BOOL    __stdcall CloseHandle(HANDLE h);
__declspec(dllimport) void    __stdcall ExitProcess(DWORD code);

void _start(void)
{
    static const char msg1[] = "[WIN32] hello from a real Windows PE32+ (mingw-w64) running on Fhzfhos\r\n";
    static const char msg2[] = "[WIN32] GetStdHandle + WriteFile worked; CloseHandle/ExitProcess next\r\n";
    HANDLE h = GetStdHandle((DWORD)-11);          /* STD_OUTPUT_HANDLE */
    DWORD written = 0;
    DWORD64 t = GetTickCount64();

    WriteFile(h, msg1, (DWORD)(sizeof(msg1) - 1), &written, 0);
    WriteFile(h, msg2, (DWORD)(sizeof(msg2) - 1), &written, 0);

    (void)t;
    CloseHandle(h);
    ExitProcess(0);
    for (;;) { }
}
