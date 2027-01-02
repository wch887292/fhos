/* ============================================================
 * Stage1.13 FAT32 写边界验收程序（真实 mingw PE32+，fhcrt stdio）
 *
 * 小文件用例（PERSIST/W32FILE）只覆盖单簇。本程序专压多簇边界：
 *   1) BIG.TXT 首写 4096B（spc=1、512B/簇时正好 8 簇）；
 *   2) 追加 1500B（从第 9 簇簇首起，跨 3 簇），总长 5596，
 *      末尾放固定 TAIL 魔串；重开一次性读回逐字节校验；
 *   3) SHRINK.TXT 先写 3000B，再以 "w" 覆盖为很短内容，验证
 *      由长改短时目录 size 收缩、旧链回收、读回不拖旧尾巴；
 *   4) 掉电重启后（BIG.TXT 已存在）只做只读复核。
 *
 * 结果走 puts -> SYS_FC_WRITE -> COM1：
 *   FS_WRITE_OK / FS_WRITE_FAIL ...；FS_REBOOT_OK / FS_REBOOT_FAIL。
 * ============================================================ */

typedef unsigned long long size_t;
typedef unsigned int u32;
typedef unsigned char u8;

__declspec(dllimport) void  *fopen(const char *name, const char *mode);
__declspec(dllimport) int    fclose(void *f);
__declspec(dllimport) size_t fwrite(const void *buf, size_t sz, size_t n, void *f);
__declspec(dllimport) size_t fread(void *buf, size_t sz, size_t n, void *f);
__declspec(dllimport) int    puts(const char *s);
__declspec(dllimport) void   ExitProcess(unsigned int code);

#define BIG_NAME "BIG.TXT"
#define SHR_NAME "SHRINK.TXT"

#define N1 4096u          /* 首段：整 8 簇 */
#define N2 1500u          /* 追加段：跨簇 */
#define BIG_TOTAL (N1 + N2)   /* 5596 */
#define LONG_LEN 3000u    /* 收缩前的长文件 */

static const char TAIL[] = "FSBIG-TAIL-7F3A9C21";   /* 19B，位于 BIG 末尾 */
#define TAIL_LEN ((u32)(sizeof(TAIL) - 1))

static const char SHR_DATA[] = "SHRUNK-SHORT-CONTENT-0123456789";
#define SHR_LEN ((u32)(sizeof(SHR_DATA) - 1))

/* 可打印、随全局偏移变化的确定性字节（周期足够长，错链/重叠容易暴露） */
static u8 pat(u32 off)
{
    return (u8)(0x20u + ((off * 37u + (off >> 5) * 13u) % 95u));
}

static int mem_eq(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

/* 校验 BIG 全文：除末尾 TAIL 外都应等于 pat(全局偏移) */
static int check_big(const char *b, u32 n)
{
    u32 i;
    if (n != BIG_TOTAL) return 0;
    for (i = 0; i + TAIL_LEN < BIG_TOTAL; i++) {
        if ((u8)b[i] != pat(i)) return 0;
    }
    /* 上面循环到 BIG_TOTAL-TAIL_LEN-1；末尾 TAIL_LEN 单独比 */
    if (!mem_eq(b + BIG_TOTAL - TAIL_LEN, TAIL, TAIL_LEN)) return 0;
    return 1;
}

/* 读整个文件到 buf（容量 cap），返回字节数；打不开返回 -1 */
static long read_all(const char *name, char *buf, u32 cap)
{
    void *f = fopen(name, "r");
    size_t n;
    if (!f) return -1;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return (long)n;
}

static int write_big(void)
{
    static char buf[BIG_TOTAL + 1];   /* 写/读复用，多留 1B 余量 */
    void *f;
    u32 j;
    size_t w;

    /* 首段 N1 */
    for (j = 0; j < N1; j++) buf[j] = (char)pat(j);
    f = fopen(BIG_NAME, "w");
    if (!f) { puts("FS_WRITE_FAIL big-open-w"); return -1; }
    w = fwrite(buf, 1, N1, f);
    fclose(f);
    if (w != N1) { puts("FS_WRITE_FAIL big-write1"); return -1; }

    /* 追加 N2，pattern 按全局偏移；末尾覆盖 TAIL */
    for (j = 0; j < N2; j++) buf[j] = (char)pat(N1 + j);
    for (j = 0; j < TAIL_LEN; j++)
        buf[N2 - TAIL_LEN + j] = TAIL[j];

    f = fopen(BIG_NAME, "a");
    if (!f) { puts("FS_WRITE_FAIL big-open-a"); return -1; }
    w = fwrite(buf, 1, N2, f);
    fclose(f);
    if (w != N2) { puts("FS_WRITE_FAIL big-append"); return -1; }

    /* 同会话重开读回 */
    {
        long n = read_all(BIG_NAME, buf, sizeof(buf));
        if (n != (long)BIG_TOTAL || !check_big(buf, (u32)n)) {
            puts("FS_WRITE_FAIL big-verify");
            return -1;
        }
    }
    return 0;
}

static int write_shrink(void)
{
    static char buf[4096];
    void *f;
    long n;
    u32 i;

    /* 先写长文件 */
    for (i = 0; i < LONG_LEN; i++) buf[i] = 'X';
    f = fopen(SHR_NAME, "w");
    if (!f) { puts("FS_WRITE_FAIL shr-open-long"); return -1; }
    fwrite(buf, 1, LONG_LEN, f);
    fclose(f);

    /* 同名覆盖为很短内容：目录 size 必须收缩，旧长链被回收 */
    f = fopen(SHR_NAME, "w");
    if (!f) { puts("FS_WRITE_FAIL shr-open-short"); return -1; }
    fwrite(SHR_DATA, 1, SHR_LEN, f);
    fclose(f);

    /* 读回：fread 请求远大于 SHR_LEN，应在 EOF 处恰好返回 SHR_LEN，
     * 不能拖出旧的 'X' 尾巴（内核按目录 size 截断）。 */
    for (i = 0; i < sizeof(buf); i++) buf[i] = 0;
    n = read_all(SHR_NAME, buf, sizeof(buf));
    if (n != (long)SHR_LEN || !mem_eq(buf, SHR_DATA, SHR_LEN)) {
        puts("FS_WRITE_FAIL shr-verify");
        return -1;
    }
    return 0;
}

void _start(void)
{
    void *probe = fopen(BIG_NAME, "r");

    if (probe) {
        /* ---- 重启后：只读复核两个文件的最终落盘状态 ---- */
        static char buf[(BIG_TOTAL > 4096 ? BIG_TOTAL : 4096) + 1];
        long nb, ns;
        fclose(probe);

        nb = read_all(BIG_NAME, buf, BIG_TOTAL + 1);
        if (nb != (long)BIG_TOTAL || !check_big(buf, (u32)nb)) {
            puts("FS_REBOOT_FAIL big");
            ExitProcess(1);
        }
        ns = read_all(SHR_NAME, buf, 4096);
        if (ns != (long)SHR_LEN) {
            puts("FS_REBOOT_FAIL shr-size");
            ExitProcess(1);
        }
        if (!mem_eq(buf, SHR_DATA, SHR_LEN)) {
            puts("FS_REBOOT_FAIL shr-data");
            ExitProcess(1);
        }
        puts("FS_REBOOT_OK");
        ExitProcess(0);
    }

    /* ---- 首次：多簇写 + 追加 + 覆盖收缩 ---- */
    if (write_big() != 0) ExitProcess(1);
    if (write_shrink() != 0) ExitProcess(1);
    puts("FS_WRITE_OK");
    ExitProcess(0);

    for (;;) { }
}
