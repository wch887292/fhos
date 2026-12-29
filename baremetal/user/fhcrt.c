/* ============================================================
 * fhcrt —— FhOS 的用户态 CRT 支撑库（Stage1.8.4）
 *
 * 为什么需要它：
 *   mingw-w64 编出来的标准程序（普通 main()）在启动前要跑 mainCRTStartup，
 *   它要 __getmainargs / _initterm / __set_app_type，跑完 main 还要 printf。
 *   printf 在 mingw 里最后落到 msvcrt，而 msvcrt 的 vfprintf 必须真正解析
 *   x64 va_list —— 这件事没法在内核里做（寄存器溢出区在用户栈上），
 *   所以这一层必须跑在用户态。
 *
 * 做法：
 *   本文件用 mingw 按 Windows x64 调用约定编译成位置相关的裸代码，装载时被
 *   铺到固定的 FHCRT_BASE。目标程序 IAT 里每个 msvcrt/kernel32 符号都指向
 *   这里的实现，于是"调了个 Windows API"变成"跳进我们自己的用户态代码"。
 *   需要内核帮忙的动作（输出、要内存、退出）统一走 int 0x80 / SYS_FC_*。
 *
 * 约束：freestanding，不能用任何标准头文件；不依赖 SSE；不依赖任何库。
 * ============================================================ */

typedef unsigned long long u64;
typedef long long          i64;
typedef unsigned int       u32;
typedef int                i32;
typedef unsigned short     u16;
typedef unsigned char      u8;
typedef unsigned long long size_t_f;

/* ---- FhOS 系统调用 ---- */
#define SYS_FC_WRITE 40u        /* (buf, len) -> 写控制台+串口 */
#define SYS_FC_BRK   41u        /* (need) -> 新堆顶，失败 0 */
#define SYS_FC_EXIT  42u        /* (code) 不返回 */
#define SYS_FC_TICKS 43u        /* () -> ms */
#define SYS_FC_PUTCH 44u        /* (ch) 单字符输出，按值传 */

static inline u64 fc_sys(u64 nr, u64 a, u64 b, u64 c)
{
    u64 ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(nr), "D"(a), "S"(b), "d"(c)
                      : "memory", "rcx", "r11");
    return ret;
}

/* ---- 小工具（自己实现，避免 -fno-builtin 下找不到符号） ---- */
static size_t_f s_len(const char *s)
{
    size_t_f n = 0;
    while (s && s[n]) n++;
    return n;
}

static int s_cmp_n(const char *a, const char *b, size_t_f n)
{
    size_t_f i;
    for (i = 0; i < n; i++) {
        u8 ca = (u8)a[i], cb = (u8)b[i];
        if (ca != cb) return (int)ca - (int)cb;
        if (!ca) return 0;
    }
    return 0;
}

static void m_set(void *d, int c, size_t_f n)
{
    u8 *p = (u8 *)d;
    while (n--) *p++ = (u8)c;
}

/* ---- 输出 ---- */
static void fc_puts(const char *s, size_t_f n)
{
    if (n) fc_sys(SYS_FC_WRITE, (u64)s, (u64)n, 0);
}

/* ---- 堆：向内核要 brk，自己做 bump + 单链表 free ---- */
#define FHCRT_HEAP_CHUNK (64u * 1024u)
#define FHCRT_ALIGN      16u

static u8  *g_brk;          /* 当前推进位置（内核已映射到这儿） */
static u8  *g_brk_end;      /* 已向内核要到的上界 */
static void *g_free_list;   /* 已释放块，头 16 字节是 next+size */

typedef struct blk {
    struct blk *next;
    size_t_f    size;
} blk;

static void *fc_malloc(size_t_f n)
{
    blk *b;
    size_t_f need = (n + FHCRT_ALIGN - 1) & ~(size_t_f)(FHCRT_ALIGN - 1);

    /* 1) 先看 free list 里有没有够的 */
    {
        blk **pp = (blk **)&g_free_list;
        while (*pp) {
            if ((*pp)->size >= need + sizeof(blk)) {
                b = *pp;
                *pp = b->next;
                return (u8 *)b + FHCRT_ALIGN;
            }
            pp = &(*pp)->next;
        }
    }

    /* 2) bump */
    if (!g_brk || g_brk + need + FHCRT_ALIGN > g_brk_end) {
        u64 grew = fc_sys(SYS_FC_BRK, need + FHCRT_ALIGN + FHCRT_HEAP_CHUNK, 0, 0);
        if (!grew) return 0;
        g_brk     = (u8 *)grew;              /* 内核返回的是新块起点 */
        g_brk_end = g_brk + need + FHCRT_ALIGN + FHCRT_HEAP_CHUNK;
    }

    b = (blk *)g_brk;
    b->next = 0;
    b->size = need;
    g_brk  += sizeof(blk) + need;
    return (u8 *)b + FHCRT_ALIGN;
}

static void fc_free(void *p)
{
    blk *b;
    if (!p) return;
    b = (blk *)((u8 *)p - FHCRT_ALIGN);
    b->next = (blk *)g_free_list;
    g_free_list = b;
}

/* ============================================================
 * 格式化：只做整数/字符串/字符，够普通程序用（浮点不支持）
 * 支持：%d %i %u %x %X %c %s %p %% 以及 width / 0 / - 修饰
 * ============================================================ */
typedef __builtin_va_list va_list_t;

static char *fmt_uint(char *p, u64 v, u32 base, int upper, int width, int zero, int left)
{
    char tmp[24];
    int  n = 0, pad;

    if (base == 16 && upper) {
        /* 大写 */
        const char *U = "0123456789ABCDEF";
        do { tmp[n++] = U[v % 16u]; v /= 16u; } while (v);
    } else if (base == 16) {
        const char *L = "0123456789abcdef";
        do { tmp[n++] = L[v % 16u]; v /= 16u; } while (v);
    } else {
        do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
    }

    pad = width - n;
    if (!left) for (; pad > 0; pad--) *p++ = (char)(zero ? '0' : ' ');
    while (n) *p++ = tmp[--n];
    if (left) for (; pad > 0; pad--) *p++ = ' ';
    return p;
}

/* 把格式化结果直接写出去（分段 flush，不占用大缓冲） */
static int fc_vformat(const char *fmt, va_list_t ap)
{
    char buf[512];
    char *p = buf;
    int  total = 0;

#define FLUSH() do { \
        if (p > buf) { fc_puts(buf, (size_t_f)(p - buf)); total += (int)(p - buf); p = buf; } \
    } while (0)

    while (*fmt) {
        if (p - buf > (int)sizeof(buf) - 128) FLUSH();

        if (*fmt != '%') { *p++ = *fmt++; continue; }
        fmt++;

        {
            int  left = 0, zero = 0, width = 0;
            char c;

            for (;;) {
                if (*fmt == '-') { left = 1; fmt++; continue; }
                if (*fmt == '0') { zero = 1; fmt++; continue; }
                break;
            }
            while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
            /* 跳过长度修饰与 64 位修饰 */
            while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z' || *fmt == 'I' ||
                   *fmt == '6' || *fmt == '4' || *fmt == '3' || *fmt == '2') fmt++;

            c = *fmt;
            if (!c) break;
            fmt++;

            switch (c) {
            case 'd': case 'i': {
                i64 v = __builtin_va_arg(ap, i64);
                if (v < 0) { *p++ = '-'; v = -v; }
                p = fmt_uint(p, (u64)v, 10, 0, width, zero, left);
                break;
            }
            case 'u':
                p = fmt_uint(p, __builtin_va_arg(ap, u64), 10, 0, width, zero, left);
                break;
            case 'x':
                p = fmt_uint(p, __builtin_va_arg(ap, u64), 16, 0, width, zero, left);
                break;
            case 'X':
                p = fmt_uint(p, __builtin_va_arg(ap, u64), 16, 1, width, zero, left);
                break;
            case 'p':
                *p++ = '0'; *p++ = 'x';
                p = fmt_uint(p, (u64)__builtin_va_arg(ap, void *), 16, 0, 16, 1, 0);
                break;
            case 'c':
                *p++ = (char)__builtin_va_arg(ap, int);
                break;
            case 's': {
                const char *s = __builtin_va_arg(ap, const char *);
                size_t_f n;
                if (!s) s = "(null)";
                n = s_len(s);
                if (width > (int)n && !left) { int k = width - (int)n; while (k-- > 0) *p++ = ' '; }
                while (n--) *p++ = *s++;
                if (width > 0 && left) { /* 左对齐补空格 */
                    int used = (int)s_len(s); (void)used;
                }
                break;
            }
            case '%':
                *p++ = '%';
                break;
            default:
                *p++ = '%'; *p++ = c;
                break;
            }
        }
    }
    FLUSH();
#undef FLUSH
    return total;
}

/* ============================================================
 * 对外符号（全部按 Windows x64 调用约定 —— mingw 默认）
 * ============================================================ */

/* ---- msvcrt: stdio ---- */
typedef struct { u8 raw[48]; } FH_FILE;

static FH_FILE g_iob[3];

/* 让 mingw 的 __mingw_vfprintf 认为这是"可写 + 无缓冲"的流：
 *   _flag = _IOWRT(0x02) | _IONBF(0x04)，_file = 1
 * 真正的输出由下面的 fwrite/fputc 直接打到控制台，不看这个结构。 */
void *__iob_func(void)
{
    static int inited = 0;
    if (!inited) {
        int i;
        for (i = 0; i < 3; i++) {
            *(int *)(g_iob[i].raw + 24) = 0x06;   /* _flag */
            *(int *)(g_iob[i].raw + 28) = 0;      /* _file（stdin=0/stdout=1/stderr=2 下面覆盖） */
        }
        *(int *)(g_iob[0].raw + 28) = 0;
        *(int *)(g_iob[1].raw + 28) = 1;
        *(int *)(g_iob[2].raw + 28) = 2;
        inited = 1;
    }
    return (void *)g_iob;
}

int vfprintf(FH_FILE *f, const char *fmt, va_list_t ap)
{
    (void)f;
    return fc_vformat(fmt, ap);
}

int fprintf(FH_FILE *f, const char *fmt, ...)
{
    va_list_t ap;
    int r;
    (void)f;
    __builtin_va_start(ap, fmt);
    r = fc_vformat(fmt, ap);
    __builtin_va_end(ap);
    return r;
}

size_t_f fwrite(const void *buf, size_t_f size, size_t_f cnt, FH_FILE *f)
{
    (void)f;
    if (!buf) return 0;
    fc_puts((const char *)buf, size * cnt);
    return cnt;
}

int fputc(int c, FH_FILE *f)
{
    (void)f;
    fc_sys(SYS_FC_PUTCH, (u64)(u8)c, 0, 0);
    return (u8)c;
}

/* ---- msvcrt: 内存 ---- */
void *malloc(size_t_f n)              { return fc_malloc(n); }
void  free(void *p)                   { fc_free(p); }
void *calloc(size_t_f n, size_t_f m)  { void *p = fc_malloc(n * m); if (p) m_set(p, 0, n * m); return p; }

void *memcpy(void *d, const void *s, size_t_f n)
{
    u8 *dp = (u8 *)d;
    const u8 *sp = (const u8 *)s;
    while (n--) *dp++ = *sp++;
    return d;
}

size_t_f strlen(const char *s)                    { return s_len(s); }
int      strncmp(const char *a, const char *b, size_t_f n) { return s_cmp_n(a, b, n); }

size_t_f wcslen(const u16 *s)
{
    size_t_f n = 0;
    while (s && s[n]) n++;
    return n;
}

/* lconv：localeconv 返回的最小结构（只要 decimal_point 非空） */
static char g_decpt[] = ".";
static struct { char *dp; char *ts; char *th; char *gr; char *em; char *cs;
                char *ms; char *md; char *ncs; char *nms; char *nmd;
                char *ip; char *ifs; char *mts; char *mth; char *mgr;
                char int_frac_digits; char frac_digits;
                char cs_precedes; char sep_by_space; char sign_posn;
                char p_cs_precedes; char p_sep_by_space; char p_sign_posn;
                char n_cs_precedes; char n_sep_by_space; char n_sign_posn; } g_lconv;

void *localeconv(void)
{
    g_lconv.dp = g_decpt;
    g_lconv.ts = g_decpt;
    return (void *)&g_lconv;
}

/* ---- msvcrt: 启动链数据/函数 ----
 * 注意：fhcrt 是按 . = 0 链接的裸 blob，装载基址由内核定，装载时不做重定位。
 * 所以**任何写进 .data/.rdata 的绝对指针都只能存 RVA，是错的**。
 * 这里所有指向自身数据的指针一律留到运行时用 RIP 相对 lea 现算出绝对地址。 */
static char fc_progname[] = "PROG.EXE";
char *_acmdln     = 0;
char **__initenv  = 0;
int   _commode = 0;
int   _fmode   = 0;
static int g_errno = 0;

static char *g_argv[2];
static char *g_envp[1];

static void fc_init_ptrs(void)
{
    if (_acmdln) return;                 /* 幂等 */
    _acmdln    = fc_progname;
    g_argv[0]  = fc_progname;
    g_argv[1]  = 0;
    g_envp[0]  = 0;
    __initenv  = g_envp;
}

int * _errno(void) { return &g_errno; }

void __set_app_type(int t)      { (void)t; }
void __setusermatherr(void *f)  { (void)f; }
int  __lconv_init(void)          { return 0; }
u32  ___lc_codepage_func(void)   { return 1252u; }
int  ___mb_cur_max_func(void)    { return 1; }

void __getmainargs(int *argc, char ***argv, char ***env, int dowild, void *si)
{
    (void)dowild; (void)si;
    fc_init_ptrs();
    if (argc) *argc = 1;
    if (argv) *argv = g_argv;
    if (env)  *env  = g_envp;
}

/* _initterm：.CRT 段里是函数指针数组，逐项调用非空的 */
void _initterm(void (**first)(void), void (**last)(void))
{
    fc_init_ptrs();
    if (!first) return;
    while (first < last) {
        if (*first) (*first)();
        first++;
    }
}

int  _onexit(void *f)  { (void)f; return 0; }
void _cexit(void)      { }
void _amsg_exit(int c) { fc_sys(SYS_FC_EXIT, (u64)c, 0, 0); for (;;) {} }
void _lock(int f)      { (void)f; }
void _unlock(int f)    { (void)f; }

void exit(int code)
{
    fc_sys(SYS_FC_EXIT, (u64)code, 0, 0);
    for (;;) { }
}

void abort(void)
{
    exit(3);
}

void *signal(int sig, void *handler) { (void)sig; (void)handler; return 0; }

char *strerror(int e) { (void)e; return "error"; }

/* __C_specific_handler：SEH 表项处理器，这里不接异常 */
int __C_specific_handler(void *a, void *b, void *c, void *d)
{
    (void)a; (void)b; (void)c; (void)d;
    return 1;   /* ExceptionContinueSearch */
}

/* ---- kernel32 ---- */
u64 Sleep(u32 ms)
{
    fc_sys(43u, 0, 0, 0);          /* 唤醒一次，避免被优化掉 */
    (void)fc_sys(SYS_FC_TICKS, 0, 0, 0);
    {
        u64 start = fc_sys(SYS_FC_TICKS, 0, 0, 0);
        while (fc_sys(SYS_FC_TICKS, 0, 0, 0) - start < ms) { }
    }
    return 0;
}

u32 GetLastError(void) { return 0; }

void GetStartupInfoA(void *si)
{
    if (si) m_set(si, 0, 104);
}

void InitializeCriticalSection(void *cs) { if (cs) m_set(cs, 0, 40); }
void EnterCriticalSection(void *cs)      { (void)cs; }
void LeaveCriticalSection(void *cs)      { (void)cs; }
void DeleteCriticalSection(void *cs)     { (void)cs; }

int IsDBCSLeadByteEx(u32 cp, u8 ch) { (void)cp; (void)ch; return 0; }

u64 TlsGetValue(u32 idx) { (void)idx; return 0; }

int VirtualProtect(void *addr, size_t_f size, u32 prot, u32 *old)
{
    (void)addr; (void)size; (void)prot;
    if (old) *old = 0x40;      /* PAGE_EXECUTE_READWRITE */
    return 1;
}

int VirtualQuery(const void *addr, void *buf, size_t_f len)
{
    u8 *b = (u8 *)buf;
    (void)addr; (void)len;
    if (b) {
        m_set(b, 0, 48);
        *(u64 *)(b + 0)  = (u64)addr;   /* BaseAddress */
        *(u64 *)(b + 8)  = (u64)addr;
        *(u32 *)(b + 16) = 0x1000;      /* MEM_COMMIT */
        *(u32 *)(b + 20) = 0x04;        /* PAGE_READWRITE */
    }
    return 48;
}

int MultiByteToWideChar(u32 cp, u32 flags, const char *src, int srclen,
                        u16 *dst, int dstlen)
{
    int n = 0;
    (void)cp; (void)flags;
    if (!src) return 0;
    while (src[n] && (srclen < 0 || n < srclen)) n++;
    if (!dst) return n;
    if (dstlen < n) n = dstlen;
    { int i; for (i = 0; i < n; i++) dst[i] = (u16)(u8)src[i]; }
    return n;
}

int WideCharToMultiByte(u32 cp, u32 flags, const u16 *src, int srclen,
                        char *dst, int dstlen, const char *defch, int *used)
{
    int n = 0;
    (void)cp; (void)flags; (void)defch;
    if (!src) return 0;
    while (src[n] && (srclen < 0 || n < srclen)) n++;
    if (!dst) return n;
    if (dstlen < n) n = dstlen;
    { int i; for (i = 0; i < n; i++) dst[i] = (char)(u8)src[i]; }
    if (used) *used = 0;
    return n;
}

int SetUnhandledExceptionFilter(void *f) { (void)f; return 0; }
