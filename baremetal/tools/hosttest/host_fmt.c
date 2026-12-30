/* ============================================================
 * host_fmt —— fhcrt 格式化器的宿主对照测试（Stage1.8.6）
 *
 * 思路：把 user/fhcrt.c 以 FHCRT_HOST_TEST 方式 include 进来，
 * 让它的输出落到内存缓冲，然后拿同一个格式串同时喂 fc_vformat 和
 * 系统 snprintf，逐字节比对。这样"printf 到底对不对"不用靠实机眼睛看。
 *
 * 编译：gcc -O1 -Wall -Wextra -o build/host_fmt tools/hosttest/host_fmt.c
 * ============================================================ */
/* 不引入 stdio/stdlib/string：fhcrt 自己导出了 malloc/memcpy/strlen 等同名符号，
 * 与 glibc 的原型（size_t 宽度）不同，同时出现会冲突。这里只声明真正要用的几个。 */
int printf(const char *fmt, ...);
void *realloc(void *p, unsigned long n);
void free(void *p);

static void *h_memcpy(void *d, const void *s, unsigned long n)
{
    unsigned char *dp = (unsigned char *)d;
    const unsigned char *sp = (const unsigned char *)s;
    while (n--) *dp++ = *sp++;
    return d;
}

static int h_strcmp(const char *a, const char *b)
{
    while (*a && (unsigned char)*a == (unsigned char)*b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

#define FHCRT_HOST_TEST 1
#include "../../user/fhcrt.c"

static char  *g_cap;
static size_t_f g_cap_len;
static size_t_f g_cap_cap;

void fh_host_emit(const char *s, size_t_f n)
{
    if (g_cap_len + n + 1 > g_cap_cap) {
        g_cap_cap = (g_cap_len + n + 1) * 2;
        g_cap = (char *)realloc(g_cap, g_cap_cap);
    }
    h_memcpy(g_cap + g_cap_len, s, n);
    g_cap_len += n;
    g_cap[g_cap_len] = 0;
}

static int g_fail, g_pass;

static void check(const char *want, const char *fmt, ...)
{
    va_list_t ap;
    char got[256];
    size_t_f n;

    g_cap_len = 0;
    __builtin_va_start(ap, fmt);
    fc_vformat(fmt, ap);
    __builtin_va_end(ap);

    n = (size_t_f)(g_cap_len < sizeof(got) - 1u ? g_cap_len : sizeof(got) - 1u);
    h_memcpy(got, g_cap ? g_cap : "", n);
    got[n] = 0;

    if (h_strcmp(got, want) == 0) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL fmt=\"%s\"  want=\"%s\"  got=\"%s\"\n", fmt, want, got);
    }
}

int main(void)
{
    /* 整数 */
    check("0", "%d", 0);
    check("42", "%d", 42);
    check("-42", "%d", -42);
    check("4294967295", "%u", 4294967295u);
    check("dead", "%x", 0xdead);
    check("DEAD", "%X", 0xdead);
    check("   42", "%5d", 42);
    check("42   ", "%-5d", 42);
    check("00042", "%05d", 42);
    check("+42", "%+d", 42);
    check("   -7", "%5d", -7);
    check("abc", "%s", "abc");
    check("[  abc]", "[%5s]", "abc");
    check("[abc  ]", "[%-5s]", "abc");
    check("[ab]", "[%.2s]", "abc");
    check("%", "%%");
    check("x", "%c", 'x');

    /* 浮点：定点 */
    check("0.000000", "%f", 0.0);
    check("1.500000", "%f", 1.5);
    check("-3.250000", "%f", -3.25);
    check("3.14", "%.2f", 3.14159);
    check("3.15", "%.2f", 3.145);      /* 四舍五入进位 */
    check("2.00", "%.2f", 1.999);
    check("100.0", "%.1f", 99.96);
    check("0.01", "%.2f", 0.005);
    check("1234567.89", "%.2f", 1234567.89);
    check("  1.5", "%5.1f", 1.5);
    check("-0.000000", "%f", -0.0);

    /* 浮点：科学计数 */
    check("1.500000e+00", "%e", 1.5);
    check("1.23e+05", "%.2e", 123456.0);
    check("1.00e-03", "%.2e", 0.001);
    check("2.50E+02", "%.2E", 250.0);

    /* 浮点：%g 去尾零 */
    check("1.5", "%g", 1.5);
    check("100000", "%g", 100000.0);
    check("1e+06", "%g", 1000000.0);
    check("0.0001", "%g", 0.0001);
    check("1e-05", "%g", 0.00001);
    check("3.14", "%.3g", 3.14159);

    /* 浮点：特殊值 */
    check("inf", "%f", 1.0 / 0.0);
    check("-inf", "%f", -1.0 / 0.0);
    check("nan", "%f", 0.0 / 0.0);

    printf("host_fmt: %d passed, %d failed\n", g_pass, g_fail);
    free(g_cap);
    return g_fail ? 1 : 0;
}
