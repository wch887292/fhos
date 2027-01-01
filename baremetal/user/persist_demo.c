/* ============================================================
 * Stage1.11 用户态写文件持久化验收程序（真实 mingw-w64 PE32+）
 *
 * 与 win32_hello.c 一样用 _start 裸入口（-nostartfiles），但文件 I/O
 * 走 fhcrt 提供的 msvcrt stdio：fopen/fwrite/fclose/fread。
 * fhcrt 在 fclose 时通过 SYS_FILE_WRITEOUT / SYS_FILE_APPEND 整文件
 * 落盘，内核 FAT32 + AHCI FLUSH 保证掉电不丢。
 *
 * 程序自身按"文件是否已存在"区分首次/重启：
 *   不存在 -> 新建写首段 + 追加次段，重开读回比对，打印 PE_WRITE_OK；
 *   已存在 -> 只读比对，打印 PE_REBOOT_OK（由掉电重启后的第二次启动触发）。
 * 结果标记走 fhcrt puts -> SYS_FC_WRITE -> COM1，供无头脚本判定。
 * ============================================================ */

typedef unsigned long long size_t;

__declspec(dllimport) void  *fopen(const char *name, const char *mode);
__declspec(dllimport) int    fclose(void *f);
__declspec(dllimport) size_t fwrite(const void *buf, size_t sz, size_t n, void *f);
__declspec(dllimport) size_t fread(void *buf, size_t sz, size_t n, void *f);
__declspec(dllimport) int    puts(const char *s);
__declspec(dllimport) void   ExitProcess(unsigned int code);

#define PTEST_NAME "PETEST.TXT"
#define PTEST_SEG1 "PE-PERSIST-SEG1-0123456789\n"
#define PTEST_SEG2 "PE-PERSIST-SEG2-ABCDEFGHIJ\n"
#define PTEST_EXPECT PTEST_SEG1 PTEST_SEG2

static int pe_eq(const char *a, const char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

void _start(void)
{
    static char buf[160];
    const unsigned int total = (unsigned int)(sizeof(PTEST_EXPECT) - 1);
    void *f;
    size_t n;

    /* ---- 重启后分支：文件必须已存在且内容完整 ---- */
    f = fopen(PTEST_NAME, "r");
    if (f) {
        n = fread(buf, 1, total + 1, f);
        fclose(f);
        if (n == total && pe_eq(buf, PTEST_EXPECT, total))
            puts("PE_REBOOT_OK");
        else
            puts("PE_REBOOT_FAIL");
        ExitProcess(0);
        for (;;) { }
    }

    /* ---- 首次分支：新建覆盖写 ---- */
    f = fopen(PTEST_NAME, "w");
    if (!f) { puts("PE_WRITE_FAIL open-w"); ExitProcess(1); }
    fwrite(PTEST_SEG1, 1, sizeof(PTEST_SEG1) - 1, f);
    fclose(f);

    /* ---- 追加写（fhcrt "a" 流 -> SYS_FILE_APPEND） ---- */
    f = fopen(PTEST_NAME, "a");
    if (!f) { puts("PE_WRITE_FAIL open-a"); ExitProcess(1); }
    fwrite(PTEST_SEG2, 1, sizeof(PTEST_SEG2) - 1, f);
    fclose(f);

    /* ---- 同会话重开读回 ---- */
    f = fopen(PTEST_NAME, "r");
    if (!f) { puts("PE_WRITE_FAIL reopen"); ExitProcess(1); }
    n = fread(buf, 1, total + 1, f);
    fclose(f);

    if (n == total && pe_eq(buf, PTEST_EXPECT, total))
        puts("PE_WRITE_OK");
    else
        puts("PE_WRITE_FAIL verify");

    ExitProcess(0);
    for (;;) { }
}
