/* ============================================================
 * fhcrt —— Fhzfhos 的用户态 CRT 支撑库（Stage1.8.4）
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

/* ---- Fhzfhos 系统调用 ---- */
#define SYS_FC_WRITE 40u        /* (buf, len) -> 写控制台+串口 */
#define SYS_FC_BRK   41u        /* (need) -> 新堆顶，失败 0 */
#define SYS_FC_EXIT  42u        /* (code) 不返回 */
#define SYS_FC_TICKS 43u        /* () -> ms */
#define SYS_FC_PUTCH 44u        /* (ch) 单字符输出，按值传 */

/* ---- 文件 I/O（Stage1.8.6） ----
 * 内核侧只有"打开/读/定位/整文件落盘"，没有随机写，所以写流是内存攒完再落盘。 */
#define SYS_FILE_OPEN     45u   /* (name, mode)      -> fd，失败 -1 */
#define SYS_FILE_CLOSE    46u   /* (fd)              -> 0 / -1 */
#define SYS_FILE_READ     47u   /* (fd, buf, len)    -> 实读字节数 / -1 */
#define SYS_FILE_SEEK     48u   /* (fd, off, whence) -> 新位置 / -1 */
#define SYS_FILE_WRITEOUT 49u   /* (name, buf, len)  -> 写入字节数 / -1 */

/* ---- Stage1.8.7：追加写 + 目录遍历 ---- */
#define SYS_FILE_APPEND   50u   /* (name, buf, len)  -> 追加字节数 / -1 */
#define SYS_FILE_SIZE     51u   /* (name)            -> 大小 / -1 */
#define SYS_DIR_ENTRY     52u   /* (index, out)      -> 0 有 / 1 结束 / -1 错 */
/* Win32 Find 一族（fhcrt 自己也走 stub 用的同一套系统调用） */
#define SYS_W32_FINDFIRST 53u   /* (spec, finddata)  -> 句柄 / -1 */
#define SYS_W32_FINDNEXT  54u   /* (handle, finddata)-> 1 有 / 0 结束 */
#define SYS_W32_FINDCLOSE 55u   /* (handle)          -> 1 */

/* Stage2.1：命名空间操作。失败统一 -1，再用 LASTERR 取 fs_* 负码 */
#define SYS_FS_MKDIR      65u
#define SYS_FS_RMDIR      66u
#define SYS_FS_UNLINK     67u
#define SYS_FS_RENAME     68u
#define SYS_FS_TRUNCATE   69u   /* (path, size) */
#define SYS_FS_CHDIR      70u
#define SYS_FS_LASTERR    71u
#define SYS_FS_FTRUNCATE  72u   /* (fd, size) 按打开句柄截断 */

/* ---- Stage2.2b/c：输入消息 ---- */
#define SYS_INPUT_POLL    73u   /* (msg, size) -> 1 事件 / 0 空 / -1 错 */
#define SYS_INPUT_WAIT    74u   /* (msg, size, timeout_ms) -> 1 / 0 超时 / -1 */

/* 与内核 struct fhos_input_msg 一致（24 字节） */
struct fhos_input_msg {
    u32 type;   /* 1=按下 2=松开 */
    u32 key;    /* 可打印 ASCII；功能键为 0 */
    u32 sc;
    u32 flags;  /* bit0 shift / bit1 ctrl / bit2 alt / bit3 E0扩展 */
    int x, y;
};

#ifndef FHCRT_HOST_TEST
static inline u64 fc_sys(u64 nr, u64 a, u64 b, u64 c)
{
    u64 ret;
    __asm__ volatile ("int $0x80"
                      : "=a"(ret)
                      : "a"(nr), "D"(a), "S"(b), "d"(c)
                      : "memory", "rcx", "r11");
    return ret;
}
#else
static inline u64 fc_sys(u64 nr, u64 a, u64 b, u64 c)
{
    (void)nr; (void)a; (void)b; (void)c;
    return 0;
}
#endif

/* Stage2.1：最近一次 Win32 错误码（PE/host 两分支共享，GetLastError 读它） */
static u32 g_winerr = 0;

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

static void m_copy(void *d, const void *s, size_t_f n)
{
    u8 *dp = (u8 *)d;
    const u8 *sp = (const u8 *)s;
    while (n--) *dp++ = *sp++;
}

static void m_set(void *d, int c, size_t_f n)
{
    u8 *p = (u8 *)d;
    while (n--) *p++ = (u8)c;
}

/* ---- 输出 ----
 * 宿主测试（-DFHCRT_HOST_TEST）时改成写到内存/标准输出，便于和 snprintf 对照。
 * 这样格式化这套纯计算逻辑可以在 Linux 上被真实回归，而不是只在实机靠眼睛看。 */
#ifndef FHCRT_HOST_TEST
static void fc_puts(const char *s, size_t_f n)
{
    if (n) fc_sys(SYS_FC_WRITE, (u64)s, (u64)n, 0);
}
#else
static char *g_host_out;
static size_t_f g_host_len;
static void fh_host_emit(const char *s, size_t_f n);
static void fc_puts(const char *s, size_t_f n) { fh_host_emit(s, n); }
#endif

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


/* ============================================================
 * 浮点格式化（Stage1.8.6）
 * 不依赖 libm / libgcc：整数部分用 u64，小数位逐位乘 10 取整，
 * 舍入靠"多取一位看是否 >=5"；超过 u64 范围的退回科学计数法。
 * 精度上限 17 位（能表示的十进制有效位上限）。
 * ============================================================ */
static int fh_isnan(double v) { return v != v; }
/* 取符号位：-0.0 也要打负号，靠 v < 0 是判断不出来的 */
static int fh_signbit(double v)
{
    u64 bits = 0;
    m_copy(&bits, &v, 8);
    return (int)(bits >> 63);
}
static int fh_isinf(double v) { return !fh_isnan(v) && (v > 1.0e308 || v < -1.0e308); }

/* |v| 规约到 [1,10)，返回十进制指数 */
static int d_norm(double *v)
{
    int e = 0;
    double m = *v;
    if (m == 0.0) return 0;
    while (m >= 10.0) { m /= 10.0; e++; }
    while (m < 1.0)   { m *= 10.0; e--; }
    *v = m;
    return e;
}

static char *put_u64(char *p, u64 v)
{
    char t[24];
    int  n = 0;
    do { t[n++] = (char)('0' + (int)(v % 10u)); v /= 10u; } while (v);
    while (n) *p++ = t[--n];
    return p;
}

/* 生成小数位到 dig[0..prec]，多算一位用于舍入；carry=1 表示需给整数位进位 */
static void d_gen(char *dig, double a, int prec, u64 *ip_out, int *carry)
{
    double frac = a - (double)(u64)a;
    u64 iv = (u64)a;
    int i;

    if (prec < 0) prec = 6;
    if (prec > 17) prec = 17;

    for (i = 0; i <= prec; i++) {
        int d;
        frac *= 10.0;
        d = (int)frac;
        if (d < 0) d = 0;
        if (d > 9) d = 9;
        dig[i] = (char)('0' + d);
        frac -= (double)d;
    }
    *carry = 0;
    if (dig[prec] >= '5') {
        int k = prec - 1;
        while (k >= 0) {
            if (dig[k] < '9') { dig[k]++; break; }
            dig[k] = '0';
            k--;
        }
        if (k < 0) *carry = 1;
    }
    *ip_out = iv;
}

/* 去掉尾随 0（以及孤立的小数点），原地压缩，返回新长度 */
static int trim_zeros(char *s, int n)
{
    int expo = n, dot = -1, i;
    for (i = 0; i < n; i++) if (s[i] == 'e' || s[i] == 'E') { expo = i; break; }
    for (i = 0; i < expo; i++) if (s[i] == '.') dot = i;
    if (dot >= 0) {
        int j = expo - 1;
        while (j > dot && s[j] == '0') j--;
        if (j == dot) j--;
        {
            int del = expo - (j + 1), k;
            if (del > 0) {
                for (k = j + 1; k + del < n; k++) s[k] = s[k + del];
                n -= del;
                /* 小数点被删掉后可能留下 "1." */
            }
        }
    }
    return n;
}

static int fc_fmt_f(char *out, double v, int prec);
static int fc_fmt_e(char *out, double v, int prec, int upper);

static int fc_fmt_f(char *out, double v, int prec)
{
    char *p = out;
    double a = v;
    u64 ip = 0;
    char dig[20];
    int carry, i;

    if (fh_isnan(v)) { *p++ = 'n'; *p++ = 'a'; *p++ = 'n'; return (int)(p - out); }
    if (fh_isinf(v)) {
        if (fh_signbit(v)) *p++ = '-';
        *p++ = 'i'; *p++ = 'n'; *p++ = 'f';
        return (int)(p - out);
    }
    if (fh_signbit(v)) { *p++ = '-'; a = -a; }

    if (a >= 1.0e19) return fc_fmt_e(out, v, prec, 0);

    d_gen(dig, a, prec, &ip, &carry);
    ip += (u64)carry;
    p = put_u64(p, ip);
    if (prec > 0) {
        *p++ = '.';
        for (i = 0; i < prec; i++) *p++ = dig[i];
    }
    return (int)(p - out);
}

static int fc_fmt_e(char *out, double v, int prec, int upper)
{
    char *p = out;
    double a = v, m;
    u64 iv, dummy;
    char dig[20];
    int e = 0, carry, i;

    if (fh_isnan(v)) { *p++ = 'n'; *p++ = 'a'; *p++ = 'n'; return (int)(p - out); }
    if (fh_isinf(v)) {
        if (fh_signbit(v)) *p++ = '-';
        *p++ = 'i'; *p++ = 'n'; *p++ = 'f';
        return (int)(p - out);
    }
    if (fh_signbit(v)) { *p++ = '-'; a = -a; }

    if (a != 0.0) { m = a; e = d_norm(&m); } else { m = 0.0; e = 0; }

    d_gen(dig, m, prec, &dummy, &carry);
    iv = dummy + (u64)carry;
    if (iv >= 10u) { iv = 1u; e++; }

    p = put_u64(p, iv);
    if (prec > 0) {
        *p++ = '.';
        for (i = 0; i < prec; i++) *p++ = dig[i];
    }
    *p++ = (char)(upper ? 'E' : 'e');
    if (e < 0) { *p++ = '-'; e = -e; } else { *p++ = '+'; }
    if (e < 10) *p++ = '0';
    p = put_u64(p, (u64)e);
    return (int)(p - out);
}

static int fc_fmt_g(char *out, double v, int prec, int upper)
{
    double a = v < 0 ? -v : v, m = a;
    int e, n;

    if (prec <= 0) prec = 6;
    if (fh_isnan(v) || fh_isinf(v)) return fc_fmt_f(out, v, prec);
    e = (a == 0.0) ? 0 : d_norm(&m);

    if (e < -4 || e >= prec) {
        int p = prec - 1;
        if (p < 0) p = 0;
        n = fc_fmt_e(out, v, p, upper);
    } else {
        int p = prec - 1 - e;
        if (p < 0) p = 0;
        n = fc_fmt_f(out, v, p);
    }
    return trim_zeros(out, n);
}

/* 统一入口：conv 是 'f'/'F'/'e'/'E'/'g'/'G' */
static int fc_fmt_double(char *out, double v, int prec, char conv)
{
    if (prec < 0) prec = 6;
    if (prec > 17) prec = 17;
    switch (conv) {
    case 'f': case 'F': return fc_fmt_f(out, v, prec);
    case 'e':          return fc_fmt_e(out, v, prec, 0);
    case 'E':          return fc_fmt_e(out, v, prec, 1);
    case 'g':          return fc_fmt_g(out, v, prec, 0);
    case 'G':          return fc_fmt_g(out, v, prec, 1);
    default:           return fc_fmt_f(out, v, prec);
    }
}

/* 把格式化结果直接写出去（分段 flush，不占用大缓冲） */
/* 输出出口：终端流直写控制台，文件流追加到缓冲（定义见下方 stdio 段） */
static void fc_emit(const char *s, size_t_f n);

static int fc_vformat(const char *fmt, va_list_t ap)
{
    char buf[512];
    char *p = buf;
    int  total = 0;

#define FLUSH() do { \
        if (p > buf) { fc_emit(buf, (size_t_f)(p - buf)); total += (int)(p - buf); p = buf; } \
    } while (0)

    while (*fmt) {
        if (p - buf > (int)sizeof(buf) - 128) FLUSH();

        if (*fmt != '%') { *p++ = *fmt++; continue; }
        fmt++;

        {
            int  left = 0, zero = 0, width = 0, prec = -1;
            int  plus = 0, wide = 0;
            char c;

            for (;;) {
                if (*fmt == '-') { left = 1; fmt++; continue; }
                if (*fmt == '0') { zero = 1; fmt++; continue; }
                if (*fmt == '+') { plus = 1; fmt++; continue; }
                if (*fmt == ' ') { plus = 2; fmt++; continue; }
                break;
            }
            while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
            if (*fmt == '.') {
                fmt++;
                prec = 0;
                while (*fmt >= '0' && *fmt <= '9') { prec = prec * 10 + (*fmt - '0'); fmt++; }
            }
            /* 跳过长度修饰与 64 位修饰 */
            while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z' || *fmt == 'I' ||
                   *fmt == '6' || *fmt == '4' || *fmt == '3' || *fmt == '2') {
                if (*fmt == 'l' || *fmt == 'I' || *fmt == 'z') wide = 1;
                if (*fmt == 'h' || *fmt == '4' || *fmt == '2') wide = 0;
                fmt++;
            }

            c = *fmt;
            if (!c) break;
            fmt++;

            switch (c) {
            case 'd': case 'i': {
                /* Windows x64 上传 int 时高 32 位不保证是符号扩展，必须按位宽读 */
                i64 v = wide ? __builtin_va_arg(ap, i64)
                             : (i64)(i32)__builtin_va_arg(ap, i32);
                int neg  = v < 0;
                u64 uv   = neg ? (u64)(-v) : (u64)v;
                char sg  = neg ? '-' : (plus == 1 ? '+' : (plus == 2 ? ' ' : 0));
                int  nd  = 1, tot, k;
                u64  t   = uv;
                while (t >= 10u) { t /= 10u; nd++; }
                tot = nd + (sg ? 1 : 0);

                if (left) {
                    if (sg) *p++ = sg;
                    p = fmt_uint(p, uv, 10, 0, 0, 0, 1);
                    for (k = width - tot; k > 0; k--) *p++ = ' ';
                } else {
                    if (!zero) for (k = width - tot; k > 0; k--) *p++ = ' ';
                    if (sg) *p++ = sg;
                    if (zero)  for (k = width - tot; k > 0; k--) *p++ = '0';
                    p = fmt_uint(p, uv, 10, 0, 0, 0, 1);
                }
                break;
            }
            case 'u':
                p = fmt_uint(p, wide ? __builtin_va_arg(ap, u64)
                                     : (u64)(u32)__builtin_va_arg(ap, u32),
                             10, 0, width, zero, left);
                break;
            case 'x':
                p = fmt_uint(p, wide ? __builtin_va_arg(ap, u64)
                                     : (u64)(u32)__builtin_va_arg(ap, u32),
                             16, 0, width, zero, left);
                break;
            case 'X':
                p = fmt_uint(p, wide ? __builtin_va_arg(ap, u64)
                                     : (u64)(u32)__builtin_va_arg(ap, u32),
                             16, 1, width, zero, left);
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
                if (prec >= 0 && (size_t_f)prec < n) n = (size_t_f)prec;   /* %.Ns 截断 */
                if (width > (int)n && !left) { int k = width - (int)n; while (k-- > 0) *p++ = ' '; }
                { size_t_f m = n; const char *q = s;
                  while (m--) *p++ = *q++; }
                if (width > (int)n && left) { int k = width - (int)n; while (k-- > 0) *p++ = ' '; }
                break;
            }
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
                double dv = __builtin_va_arg(ap, double);
                char nb[64];
                int  nn = fc_fmt_double(nb, dv, prec, c);
                int  k;
                if (width > nn && !left) for (k = width - nn; k > 0; k--) *p++ = ' ';
                for (k = 0; k < nn; k++) *p++ = nb[k];
                if (width > nn && left) for (k = width - nn; k > 0; k--) *p++ = ' ';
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

/* 宿主对照测试只需要格式化器；stdio 段与 glibc 同名符号冲突，故整体排除 */
#ifndef FHCRT_HOST_TEST
/* ---- msvcrt: stdio（Stage1.8.6：真文件流） ----
 * 前 48 字节保持 msvcrt 的 FILE 布局：__iob_func 必须把这块交给 mingw 生成的
 * printf，它只认 _flag(+24) 和 _file(+28) 两个字段。后面是本库自己的字段。
 *
 * 写流（fopen 的 "w"/"a"）先在内存里攒，fclose 时一次性交给内核落盘 ——
 * 因为 FAT32 写路径是"整文件覆盖"，没有随机写，这个语义必须诚实暴露。
 */
typedef struct {
    u8   raw[48];
    int  fd;        /* 读流：内核 fd；std 流：0/1/2；写流：-1（不占 fd） */
    int  wmode;
    int  app;       /* 1 = 追加流（fclose 时走 SYS_FILE_APPEND） */
    u32  wbase;     /* 追加流：原文件已有长度（ftell 基准） */
    u32  nwritten;  /* 追加流：本次已写字节（缓冲内偏移） */
    u32  pos;
    u32  cap;
    u8  *buf;
    int  eof;
    int  err;
    char name[32];
    u32  magic;       /* FC_FFILE_MAGIC：把 FFILE* 与内核小句柄区分开 */
} FFILE;

#define FC_FFILE_MAGIC 0x46484631u   /* 'FHF1' */

/* 关键：__acrt_iob_func 在 mingw 内部按 48 字节步长算 stdout/stdin/stderr
 * （lea (%rcx,%rcx,2) / shl $4 = 48*i）。所以这三个"标准流"必须是一块
 * 严格 3×48 的裸区，不能是 FFILE 数组（FFILE 比 48 大，步长一错就全错）。 */
static u8 g_std[3][48];

/* 格式化目标：非空且是写流时，格式化的输出追加到它的缓冲，而不是控制台 */
static FFILE *g_fmt_target;

static char *fc_strncpy2(char *d, const char *s, size_t_f n)
{
    size_t_f i = 0;
    if (n == 0) return d;
    while (s && s[i] && i + 1 < n) { d[i] = s[i]; i++; }
    d[i] = 0;
    return d;
}

static int fc_is_std(FFILE *f)
{
    u64 p = (u64)f, b = (u64)g_std;
    if (p < b || p > b + 3u * 48u) return 0;
    return ((p - b) % 48u) == 0;
}

/* 写流缓冲：追加流的写入从 buffer 头部开始（buf 只装本次新增内容），
 * 但对外 pos（ftell）要表现为"原大小 + 已写"。两者必须分开记，
 * 否则第一次写就会落在 f->pos = 旧大小 之后，缓冲前半段是空洞。 */
static void fc_fwrite_raw(FFILE *f, const void *p, u32 n)
{
    const u8 *src = (const u8 *)p;
    u32 off;

    if (!f || !f->buf) return;
    off = f->app ? f->nwritten : f->pos;

    while (n) {
        u32 room;
        if (off >= f->cap) { f->err = 1; return; }           /* 超过缓冲上限 */
        room = f->cap - off;
        if (room > n) room = n;
        m_copy(f->buf + off, src, room);
        off += room;
        src += room;
        n   -= room;
    }

    if (f->app) { f->nwritten = off; f->pos = f->wbase + off; }
    else        { f->pos = off; }
}

static void fc_emit(const char *s, size_t_f n)
{
    if (n && g_fmt_target && g_fmt_target->wmode) {
        fc_fwrite_raw(g_fmt_target, s, (u32)n);
        return;
    }
    fc_puts(s, n);
}

void *__iob_func(void)
{
    static int inited = 0;
    if (!inited) {
        int i;
        for (i = 0; i < 3; i++) {
            m_set(g_std[i], 0, 48);
            *(int *)(g_std[i] + 24) = 0x06;   /* _flag = _IOWRT | _IONBF */
            *(int *)(g_std[i] + 28) = i;      /* _file = 0/1/2 */
        }
        inited = 1;
    }
    return (void *)g_std;
}

int vfprintf(FFILE *f, const char *fmt, va_list_t ap)
{
    int r;
    FFILE *save = g_fmt_target;
    if (f && !fc_is_std(f)) g_fmt_target = f;
    r = fc_vformat(fmt, ap);
    g_fmt_target = save;
    return r;
}

int fprintf(FFILE *f, const char *fmt, ...)
{
    va_list_t ap;
    int r;
    __builtin_va_start(ap, fmt);
    r = vfprintf(f, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

FFILE *fopen(const char *name, const char *mode)
{
    FFILE *f;
    int w;

    if (!name || !mode) return 0;
    w = (mode[0] == 'w' || mode[0] == 'a') ? 1 : 0;

    f = (FFILE *)fc_malloc(sizeof(FFILE));
    if (!f) return 0;
    m_set(f, 0, sizeof(*f));
    f->fd = -1;
    f->magic = FC_FFILE_MAGIC;
    fc_strncpy2(f->name, name, sizeof(f->name));

    if (w) {
        f->wmode = 1;
        f->app = (mode[0] == 'a') ? 1 : 0;
        if (f->app) {
            /* ftell 从原文件末尾算起：先问内核旧大小（不存在按 0 算） */
            u64 sz = fc_sys(SYS_FILE_SIZE, (u64)name, 0, 0);
            f->wbase = (sz == (u64)-1) ? 0u : (u32)sz;
            f->pos   = f->wbase;
        }
        f->cap = 512u * 1024u;
        f->buf = (u8 *)fc_malloc(f->cap);
        if (!f->buf) { fc_free(f); return 0; }
        return f;
    }

    f->fd = (int)fc_sys(SYS_FILE_OPEN, (u64)name, 0, 0);
    if (f->fd < 0) { fc_free(f); return 0; }
    return f;
}

int fclose(FFILE *f)
{
    int err = 0;
    if (!f) return -1;
    if (fc_is_std(f)) return 0;

    if (f->wmode) {
        u32 newlen = f->app ? f->nwritten : f->pos;
        if (newlen) {
            u64 r = f->app
                  ? fc_sys(SYS_FILE_APPEND, (u64)f->name, (u64)f->buf, (u64)newlen)
                  : fc_sys(SYS_FILE_WRITEOUT, (u64)f->name, (u64)f->buf, (u64)newlen);
            if (r != (u64)newlen) err = 1;
        }
        if (f->buf) fc_free(f->buf);
    } else if (f->fd >= 0) {
        fc_sys(SYS_FILE_CLOSE, (u64)f->fd, 0, 0);
    }
    fc_free(f);
    return err ? -1 : 0;
}

size_t_f fread(void *buf, size_t_f size, size_t_f cnt, FFILE *f)
{
    u32 want = (u32)(size * cnt);
    u64 n;

    if (!f || !buf || !want) return 0;
    if (fc_is_std(f) || f->wmode || f->fd < 0) { f->eof = 1; return 0; }

    n = fc_sys(SYS_FILE_READ, (u64)f->fd, (u64)buf, (u64)want);
    if (n == (u64)-1) { f->err = 1; return 0; }
    f->pos += (u32)n;
    if ((u32)n < want) f->eof = 1;
    return size ? (size_t_f)(n / size) : 0;
}

size_t_f fwrite(const void *buf, size_t_f size, size_t_f cnt, FFILE *f)
{
    u32 n = (u32)(size * cnt);
    if (!buf || !n) return 0;
    if (!f || fc_is_std(f)) { fc_puts((const char *)buf, n); return cnt; }
    if (!f->wmode) return 0;                 /* 往读流写：不支持 */
    fc_fwrite_raw(f, buf, n);
    return cnt;
}

int fputc(int c, FFILE *f)
{
    u8 ch = (u8)c;
    if (!f || fc_is_std(f)) { fc_sys(SYS_FC_PUTCH, (u64)ch, 0, 0); return (int)ch; }
    if (!f->wmode) return -1;
    fc_fwrite_raw(f, &ch, 1);
    return (int)ch;
}

int putchar(int c) { return fputc(c, (FFILE *)g_std[1]); }

int puts(const char *s)
{
    if (!s) return -1;
    fc_puts(s, s_len(s));
    fc_puts("\n", 1);
    return 0;
}

int fputs(const char *s, FFILE *f)
{
    if (!s) return -1;
    fwrite(s, 1, s_len(s), f);
    return 0;
}

/* whence: 0=SET 1=CUR 2=END；写流只支持回到开头 */
int fseek(FFILE *f, long off, int whence)
{
    if (!f) return -1;
    if (fc_is_std(f)) return -1;
    if (f->wmode) {
        if (whence == 0 && off == 0) {
            f->pos = f->app ? f->wbase : 0u;
            f->nwritten = 0;
            return 0;
        }
        return -1;
    }
    {
        u64 r = fc_sys(SYS_FILE_SEEK, (u64)f->fd, (u64)(i64)off, (u64)whence);
        if (r == (u64)-1) return -1;
        f->pos = (u32)r;
        f->eof = 0;
    }
    return 0;
}

/* Windows x64 下 long 是 32 位，ftell 返回长整型 */
long ftell(FFILE *f) { return f ? (long)f->pos : -1; }

int feof(FFILE *f)   { return f ? f->eof : 1; }
int ferror(FFILE *f) { return f ? f->err : 1; }
void clearerr(FFILE *f) { if (f) { f->eof = 0; f->err = 0; } }
int  fflush(FFILE *f) { (void)f; return 0; }
void rewind(FFILE *f) { fseek(f, 0, 0); clearerr(f); }

int fgetc(FFILE *f)
{
    u8 c;
    if (fread(&c, 1, 1, f) != 1) return -1;
    return (int)c;
}

char *fgets(char *s, int n, FFILE *f)
{
    int i = 0;
    if (!s || n <= 0 || !f) return 0;
    while (i + 1 < n) {
        u8 ch;
        if (fread(&ch, 1, 1, f) != 1) break;
        s[i++] = (char)ch;
        if (ch == '\n') break;
    }
    if (i == 0) return 0;
    s[i] = 0;
    return s;
}

int remove(const char *name) { (void)name; return -1; }   /* 删除文件尚未实现 */

/* ---- msvcrt: 目录遍历（Stage1.8.7） ----
 * 内核只给"按序号取第 N 项"，游标放在用户态（DIR 里就一个 index），
 * 内核这次调用结束没有任何状态要回收。
 *
 * 返回的 struct dirent 必须对齐 mingw 的 dirent.h：
 *   long d_ino(4) / u16 d_reclen / u16 d_namlen / char d_name[260]  = 268 字节
 * 所以这里不用自己的结构，直接按偏移填一块 268 字节的静态区。 */
struct fdir_raw {
    u32  attr;
    u32  size;
    char name[64];
};

typedef struct { u32 idx; } FDIR;

void *opendir(const char *path)
{
    FDIR *d;
    (void)path;                    /* 只支持根目录：路径参数忽略 */
    d = (FDIR *)fc_malloc(sizeof(FDIR));
    if (!d) return 0;
    d->idx = 0;
    return (void *)d;
}

void *readdir(void *dir)
{
    static u8 de[268];
    struct fdir_raw r;
    FDIR *d = (FDIR *)dir;
    u64 rc;
    u32 i;

    if (!d) return 0;
    m_set(&r, 0, sizeof(r));
    rc = fc_sys(SYS_DIR_ENTRY, (u64)d->idx, (u64)(u64 *)&r, 0);
    d->idx++;
    if (rc != 0) return 0;

    m_set(de, 0, sizeof(de));
    *(u32 *)(de + 0) = 0;                   /* d_ino  */
    *(u16 *)(de + 4) = 268;                 /* d_reclen */
    for (i = 0; i < 259 && r.name[i]; i++) de[8 + i] = (u8)r.name[i];
    *(u16 *)(de + 6) = (u16)i;              /* d_namlen */
    return (void *)de;
}

int closedir(void *dir)
{
    if (dir) fc_free(dir);
    return 0;
}

/* ---- msvcrt: _findfirst64 / _findnext64 / _findclose（Stage1.8.7） ----
 * mingw 的 <dirent.h> 在动态链接模式下直接调这三个 msvcrt 函数，
 * 所以 fhcrt 必须把 msvcrt 的 __finddata64_t 结构补齐：
 *   unsigned attrib(4 + 4 pad) / time_create(8) / time_access(8) /
 *   time_write(8) / __int64 size(8) / char name[260]   = 304 字节
 * 数据来源就是内核的 Win32 Find 接口（WIN32_FIND_DATAA 也是同一个后端）。 */
#define FINDDATA_SIZE 304

static void fc_mkfinddata(u8 *out, const u8 *wfd)
{
    u64 size;
    u32 i;

    m_set(out, 0, FINDDATA_SIZE);
    *(u32 *)(out + 0x00) = *(const u32 *)(wfd + 0x00);          /* attrib */
    size = ((u64)*(const u32 *)(wfd + 0x20) << 32) |
           (u64)*(const u32 *)(wfd + 0x24);                     /* 高/低 32 位 */
    *(u64 *)(out + 0x20) = size;
    for (i = 0; i < 259; i++) out[0x28 + i] = wfd[4 + i];
    out[0x28 + 259] = 0;
}

long long _findfirst64(const char *spec, void *out)
{
    u8 wfd[0x140];
    long long h;

    if (!spec || !out) return -1;
    m_set(wfd, 0, sizeof(wfd));
    h = (long long)fc_sys(SYS_W32_FINDFIRST, (u64)spec, (u64)(u64 *)wfd, 0);
    if (h < 0) return -1;
    fc_mkfinddata((u8 *)out, wfd);
    return h;
}

int _findnext64(long long handle, void *out)
{
    u8 wfd[0x140];
    u64 r;

    if (!out) return -1;
    m_set(wfd, 0, sizeof(wfd));
    r = fc_sys(SYS_W32_FINDNEXT, (u64)handle, (u64)(u64 *)wfd, 0);
    if (r != 1) return -1;
    fc_mkfinddata((u8 *)out, wfd);
    return 0;
}

int _findclose(long long handle)
{
    fc_sys(SYS_W32_FINDCLOSE, (u64)handle, 0, 0);
    return 0;
}

/* _fullpath：Fhzfhos 只有根目录，"绝对化"就等于原样返回 */
char *_fullpath(char *abs, const char *rel, size_t_f maxlen)
{
    u32 i = 0;
    if (!rel) return 0;
    if (!abs || maxlen == 0) return 0;
    while (rel[i] && i + 1 < maxlen) { abs[i] = rel[i]; i++; }
    abs[i] = 0;
    return abs;
}

/* ============================================================
 * Win32 文件句柄 API（Stage1.11）
 *
 * 不少真实 PE 直接调 CreateFileA/WriteFile/ReadFile/CloseHandle 而非
 * msvcrt stdio。这里在用户态把"文件句柄"直接复用上面的 FFILE 缓冲：
 *   - 文件句柄 = FFILE*（带 magic）；
 *   - GetStdHandle 返回的标准句柄是 0x10xx 小整数，WriteFile 走控制台；
 *   - 内核 Find 句柄也是小整数，CloseHandle 转给内核 SYS_W32_CLOSEHANDLE。
 *
 * 写模型与 stdio 一致：写内容在 CloseHandle -> fclose 时才整文件落盘；
 * 已存在文件只支持"整体截断覆盖"(CREATE_ALWAYS/TRUNCATE_EXISTING) 或
 * "追加扩展"(OPEN_ALWAYS)，不支持在旧内容中间随机改写。
 * ============================================================ */
#define FC_INVALID_HANDLE   ((void *)(u64)-1)
#define FC_GENERIC_READ     0x80000000u
#define FC_GENERIC_WRITE    0x40000000u
#define FC_CREATE_NEW       1u
#define FC_CREATE_ALWAYS    2u
#define FC_OPEN_EXISTING    3u
#define FC_OPEN_ALWAYS      4u
#define FC_TRUNCATE_EXISTING 5u
#define SYS_W32_CLOSEHANDLE 16u

static int fc_is_file_handle(void *h)
{
    u64 v = (u64)h;
    FFILE *f;

    /* 内核句柄（标准 0x10xx / Find 序号）是小整数；-1 类是伪句柄 */
    if (v < 0x10000ULL) return 0;
    if (v >= 0xFFFFFFFFFFFF0000ULL) return 0;
    f = (FFILE *)h;
    return f->magic == FC_FFILE_MAGIC;
}

void *CreateFileA(const char *name, u32 access, u32 share, void *sec,
                  u32 disposition, u32 flags, void *tmpl)
{
    int want_read = (access & FC_GENERIC_READ) && !(access & FC_GENERIC_WRITE);
    int exists;
    FFILE *f;

    (void)share; (void)sec; (void)flags; (void)tmpl;
    if (!name) return FC_INVALID_HANDLE;

    exists = (fc_sys(SYS_FILE_SIZE, (u64)name, 0, 0) != (u64)-1);

    if (want_read) {
        if (disposition == FC_OPEN_EXISTING && !exists)
            return FC_INVALID_HANDLE;
        f = (FFILE *)fopen(name, "r");
        if (!f && disposition == FC_OPEN_ALWAYS) {
            FFILE *c = (FFILE *)fopen(name, "w");   /* 不存在：先建空文件 */
            if (c) fclose(c);
            f = (FFILE *)fopen(name, "r");
        }
        return f ? (void *)f : FC_INVALID_HANDLE;
    }

    /* 只写 / 读写（同句柄读写暂不支持，按写处理） */
    switch (disposition) {
    case FC_CREATE_NEW:
        if (exists) return FC_INVALID_HANDLE;
        f = (FFILE *)fopen(name, "w");
        break;
    case FC_CREATE_ALWAYS:
    case FC_TRUNCATE_EXISTING:
        f = (FFILE *)fopen(name, "w");
        break;
    case FC_OPEN_ALWAYS:
        /* 已存在只能追加扩展，不存在则新建 */
        f = (FFILE *)fopen(name, exists ? "a" : "w");
        break;
    case FC_OPEN_EXISTING:
        /* 不支持打开旧文件做随机位置覆盖写：明确失败，避免静默损坏 */
        if (!exists) return FC_INVALID_HANDLE;
        return FC_INVALID_HANDLE;
    default:
        return FC_INVALID_HANDLE;
    }
    return f ? (void *)f : FC_INVALID_HANDLE;
}

int WriteFile(void *h, const void *buf, u32 len, u32 *written, void *ov)
{
    FFILE *f;
    u64 n;

    (void)ov;
    if (written) *written = 0;
    if (!h || !buf) return 0;

    if (fc_is_file_handle(h)) {
        f = (FFILE *)h;
        if (!f->wmode) return 0;            /* 读句柄不可写 */
        fc_fwrite_raw(f, buf, len);
        if (f->err) return 0;
        if (written) *written = len;
        return 1;
    }

    /* 标准输出/错误等小句柄：走控制台 + 串口（40 号内部按 512 分段） */
    n = fc_sys(SYS_FC_WRITE, (u64)buf, (u64)len, 0);
    if (n == (u64)-1) return 0;
    if (written) *written = (u32)n;
    return 1;
}

int ReadFile(void *h, void *buf, u32 len, u32 *read, void *ov)
{
    FFILE *f;
    u64 n;

    (void)ov;
    if (read) *read = 0;
    if (!fc_is_file_handle(h) || !buf) return 0;

    f = (FFILE *)h;
    if (f->wmode || f->fd < 0) return 0;

    n = fc_sys(SYS_FILE_READ, (u64)f->fd, (u64)buf, (u64)len);
    if (n == (u64)-1) { f->err = 1; return 0; }
    f->pos += (u32)n;
    if (read) *read = (u32)n;
    return 1;
}

int CloseHandle(void *h)
{
    if (!h) return 0;
    if (fc_is_file_handle(h))
        return fclose((FFILE *)h) == 0;
    /* 标准句柄 / Find 句柄：内核关闭目前是幂等成功 */
    fc_sys(SYS_W32_CLOSEHANDLE, (u64)h, 0, 0);
    return 1;
}

/* ============================================================
 * Stage2.1：目录 / 删除 / 改名 / 截断 / 当前目录（Win32 兼容层）
 *
 * 内核命名空间调用失败统一返回 -1，真正的 fs_* 负错误码要用
 * SYS_FS_LASTERR 再取一次，缓存进 g_winerr 供 GetLastError 读取。
 * ============================================================ */

/* fs.h 的 enum fs_err 负值 -> Win32 错误码 */
static void fc_seterr_from_fs(void)
{
    long long k = (long long)fc_sys(SYS_FS_LASTERR, 0, 0, 0);
    switch (k) {
        case -2:  g_winerr = 112; break;  /* NOSPC    ERROR_DISK_FULL */
        case -3:  g_winerr = 2;   break;  /* NOENT    ERROR_FILE_NOT_FOUND */
        case -4:  g_winerr = 183; break;  /* EXIST    ERROR_ALREADY_EXISTS */
        case -5:  g_winerr = 87;  break;  /* INVAL    ERROR_INVALID_PARAMETER */
        case -6:  g_winerr = 5;   break;  /* ISDIR    ERROR_ACCESS_DENIED */
        case -7:  g_winerr = 267; break;  /* NOTDIR   ERROR_DIRECTORY */
        case -8:  g_winerr = 145; break;  /* NOTEMPTY ERROR_DIR_NOT_EMPTY */
        case -9:  g_winerr = 32;  break;  /* BUSY     ERROR_SHARING_VIOLATION */
        case -10: g_winerr = 123; break;  /* NAMELEN  ERROR_INVALID_NAME */
        case -11: g_winerr = 21;  break;  /* NOFILESYS ERROR_NOT_READY */
        case -12: g_winerr = 87;  break;  /* RANGE    ERROR_INVALID_PARAMETER */
        default:  g_winerr = 31;  break;  /* IO/其它  ERROR_GEN_FAILURE */
    }
}

int CreateDirectoryA(const char *path, void *sa)
{
    (void)sa;
    if (!path) { g_winerr = 87; return 0; }
    if (fc_sys(SYS_FS_MKDIR, (u64)path, 0, 0) == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}

int RemoveDirectoryA(const char *path)
{
    if (!path) { g_winerr = 87; return 0; }
    if (fc_sys(SYS_FS_RMDIR, (u64)path, 0, 0) == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}

int DeleteFileA(const char *path)
{
    if (!path) { g_winerr = 87; return 0; }
    if (fc_sys(SYS_FS_UNLINK, (u64)path, 0, 0) == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}

int MoveFileA(const char *oldpath, const char *newpath)
{
    if (!oldpath || !newpath) { g_winerr = 87; return 0; }
    if (fc_sys(SYS_FS_RENAME, (u64)oldpath, (u64)newpath, 0) == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}

int SetCurrentDirectoryA(const char *path)
{
    if (!path) { g_winerr = 87; return 0; }
    if (fc_sys(SYS_FS_CHDIR, (u64)path, 0, 0) == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}

/* 移动文件指针。demo 用只读句柄 + FILE_BEGIN 定位后 SetEndOfFile。
 * 写缓冲流（wmode）内容在 fclose 才整文件落盘，这里只移动用户态 pos，
 * 与既有 fseek 语义一致；读流同时同步内核 fd 偏移。 */
u32 SetFilePointer(void *h, int dist, int *hi, int method)
{
    FFILE *f;
    (void)hi;
    if (!fc_is_file_handle(h)) { g_winerr = 6; return 0xFFFFFFFFu; }
    f = (FFILE *)h;

    if (method == 0) {            /* FILE_BEGIN */
        if (dist < 0) { g_winerr = 87; return 0xFFFFFFFFu; }
        f->pos = (u32)dist;
    } else if (method == 1) {     /* FILE_CURRENT */
        if (dist < 0 && (u32)(-dist) > f->pos) { g_winerr = 87; return 0xFFFFFFFFu; }
        f->pos = (u32)((int)f->pos + dist);
    } else if (method == 2) {     /* FILE_END */
        if (f->fd >= 0) {
            u64 sz = fc_sys(SYS_FILE_SEEK, (u64)f->fd, 0, 2);
            if (sz == (u64)-1) { fc_seterr_from_fs(); return 0xFFFFFFFFu; }
            f->pos = (u32)((int)sz + dist);
        } else {
            f->pos = (u32)((int)f->pos + dist);
        }
    } else {
        g_winerr = 87;
        return 0xFFFFFFFFu;
    }

    if (f->fd >= 0)
        (void)fc_sys(SYS_FILE_SEEK, (u64)f->fd, (u64)f->pos, 0);
    return f->pos;
}

/* 截断/扩展到当前文件指针位置。读句柄持有内核 fd，走 ftruncate，
 * 与 Win32 SetEndOfFile 一致（句柄保持打开，不触发路径占用拒绝）。
 * 写缓冲流（wmode）内容在 fclose 才整文件落盘，必须先 CloseHandle 落盘、
 * 再以只读方式重开定位截断，否则缓冲会在关闭时把截断结果覆盖回去。 */
int SetEndOfFile(void *h)
{
    FFILE *f;
    u64 r;
    if (!fc_is_file_handle(h)) { g_winerr = 6; return 0; }
    f = (FFILE *)h;

    if (f->fd >= 0) {
        r = fc_sys(SYS_FS_FTRUNCATE, (u64)f->fd, (u64)f->pos, 0);
    } else {
        if (!f->name[0]) { g_winerr = 6; return 0; }
        r = fc_sys(SYS_FS_TRUNCATE, (u64)f->name, (u64)f->pos, 0);
    }
    if (r == (u64)-1) {
        fc_seterr_from_fs();
        return 0;
    }
    g_winerr = 0;
    return 1;
}
#else
static void fc_emit(const char *s, size_t_f n) { fc_puts(s, n); }
#endif /* !FHCRT_HOST_TEST */

/* ---- msvcrt: 字符串（CRT 启动链要） ---- */
char *strcpy(char *d, const char *s)
{
    char *p = d;
    while (s && *s) *p++ = *s++;
    *p = 0;
    return d;
}

char *strncpy(char *d, const char *s, size_t_f n)
{
    size_t_f i = 0;
    if (n == 0) return d;
    while (s && s[i] && i + 1 < n) { d[i] = s[i]; i++; }
    while (i < n) d[i++] = 0;
    return d;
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

/* Stage2.2e：编辑框插入/删除的重叠移位会被编译器识别成 memmove。
 * 用 volatile 访问避免本实现又被降级为对 memmove 的递归调用。 */
void *memmove(void *d, const void *s, size_t_f n)
{
    volatile u8 *dp = (volatile u8 *)d;
    volatile const u8 *sp = (volatile const u8 *)s;
    size_t_f i;
    if (dp == sp || n == 0) return d;
    if (dp < sp) {
        for (i = 0; i < n; i++) dp[i] = sp[i];
    } else {
        for (i = n; i > 0; i--) dp[i - 1] = sp[i - 1];
    }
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

u32 GetLastError(void) { return g_winerr; }

/* ============================================================
 * Stage2.2c：最小 Win32 消息循环
 *
 * 内核目前只提供键盘原始事件（73 轮询 / 74 等待），没有按窗口的消息
 * 队列与 HWND/WndProc。这里把原始事件翻译成 Win32 MSG 形态，供真实 PE
 * 用 GetMessageA/PeekMessageA 链接（mingw 的 libuser32 提供同名导入桩，
 * 运行时 IAT 先解析到 fhcrt）。
 *
 * 简化约定（非完整 Win32 语义）：
 *  - 一个物理事件只产出一条消息：可打印字符的"按下"直接给 WM_CHAR，
 *    不另发 WM_KEYDOWN；功能键按下给 WM_KEYDOWN（wParam 暂为扫描码，
 *    不是标准虚拟键码）；松开给 WM_KEYUP。
 *  - hwnd 恒为 0，不做窗口过滤；PeekMessage 仅支持移除式取消息
 *    （PM_REMOVE），不支持 PM_NOREMOVE 窥探。
 *  - 没有 WM_QUIT，GetMessageA 成功时恒返回 TRUE；出错返回 0。
 * ============================================================ */
#define WM_KEYDOWN 0x0100u
#define WM_KEYUP   0x0101u
#define WM_CHAR    0x0102u

struct fhos_point { long x; long y; };

/* Win64 MSG 布局：hwnd@0 message@8 wParam@16 lParam@24 time@32 pt@36，共48 */
struct fhos_msg {
    void           *hwnd;
    u32             message;
    u32             _pad;
    u64             wParam;
    i64             lParam;
    u32             time;
    struct fhos_point pt;
};

/* Stage2.2e：set-1 扫描码 -> Windows 虚拟键码（VK）。
 * ext=1 表示带 0xE0 前缀（方向键/Delete 等扩展键）。可打印字母数字
 * 由字符推导大写 VK；无法识别时兜底返回扫描码（明确不是标准 VK）。 */
static u32 fhos_vk(u32 sc, int ext, u32 ch)
{
    if (ext) {
        switch (sc) {
        case 0x4B: return 0x25u; /* VK_LEFT  */
        case 0x48: return 0x26u; /* VK_UP    */
        case 0x4D: return 0x27u; /* VK_RIGHT */
        case 0x50: return 0x28u; /* VK_DOWN  */
        case 0x53: return 0x2Eu; /* VK_DELETE*/
        case 0x47: return 0x24u; /* VK_HOME  */
        case 0x4F: return 0x23u; /* VK_END   */
        case 0x49: return 0x21u; /* VK_PRIOR */
        case 0x51: return 0x22u; /* VK_NEXT  */
        case 0x1C: return 0x0Du; /* 小键盘回车 */
        default: break;
        }
    }
    switch (sc) {
    case 0x01: return 0x1Bu; /* VK_ESCAPE */
    case 0x0E: return 0x08u; /* VK_BACK   */
    case 0x0F: return 0x09u; /* VK_TAB    */
    case 0x1C: return 0x0Du; /* VK_RETURN */
    case 0x39: return 0x20u; /* VK_SPACE  */
    case 0x4B: return 0x25u; /* 无 E0 时的数字键盘 4 */
    default: break;
    }
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 'A';
    if (ch >= 'A' && ch <= 'Z') return ch;
    if (ch >= '0' && ch <= '9') return ch;
    return sc;
}

static void fhos_fill_msg(struct fhos_msg *m, const struct fhos_input_msg *e)
{
    unsigned i;
    int ext = (e->flags & 8u) ? 1 : 0;
    /* fhcrt 为无库 PE（无 memset 导入），手写清零 */
    for (i = 0; i < sizeof(*m); i++)
        ((unsigned char *)m)[i] = 0;
    m->time  = (u32)fc_sys(SYS_FC_TICKS, 0, 0, 0);
    /* Win32 lParam：16-23 扫描码，24 扩展键位，28-30 放 shift/ctrl/alt */
    m->lParam = (i64)((u64)(e->sc & 0xffu) << 16) |
                (ext ? ((i64)1 << 24) : 0) |
                ((i64)(e->flags & 7u) << 28);

    if (e->type == 2u) {                 /* 松开 */
        m->message = WM_KEYUP;
        m->wParam  = fhos_vk(e->sc, ext, e->key);
    } else if (e->key) {                /* 可打印/控制字符按下 -> WM_CHAR */
        m->message = WM_CHAR;
        m->wParam  = e->key;
    } else {                            /* 功能键按下 */
        m->message = WM_KEYDOWN;
        m->wParam  = fhos_vk(e->sc, ext, 0);
    }
}

int PeekMessageA(struct fhos_msg *msg, void *hwnd,
                 u32 min_filter, u32 max_filter, u32 remove)
{
    struct fhos_input_msg e;
    long r;

    (void)hwnd; (void)min_filter; (void)max_filter; (void)remove;
    if (!msg) return 0;

    r = (long)fc_sys(SYS_INPUT_POLL, (u64)&e, (u64)sizeof(e), 0);
    if (r == 1) {
        fhos_fill_msg(msg, &e);
        return 1;
    }
    return 0;
}

int GetMessageA(struct fhos_msg *msg, void *hwnd,
                u32 min_filter, u32 max_filter)
{
    struct fhos_input_msg e;

    (void)hwnd; (void)min_filter; (void)max_filter;
    if (!msg) return 0;

    for (;;) {
        /* 每次在内核最多等 1000ms，超时切片回用户态续等，避免永久阻塞 */
        u64 r = fc_sys(SYS_INPUT_WAIT, (u64)&e, (u64)sizeof(e), 1000u);
        if (r == 1) {
            fhos_fill_msg(msg, &e);
            return 1;
        }
        if (r == (u64)-1) return 0;     /* 参数/地址错误 */
        /* r==0：本片超时，继续等待 */
    }
}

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
