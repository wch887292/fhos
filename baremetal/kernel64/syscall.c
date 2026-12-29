/* ============================================================
 * 系统调用初始化与 Nt* 路由表
 * - 配置 EFER.SCE、LSTAR/STAR MSR
 * - 按调用号查表分发到 Nt* 桩函数
 * ============================================================ */

#include "syscall.h"
#include "usermode.h"
#include "win32.h"
#include "proc.h"
#include "thread.h"
#include "usermode.h"

extern void syscall_entry(void);

/* ---------- MSR 读写 ---------- */

static u64 rdmsr(u32 msr)
{
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | (u64)lo;
}

static void wrmsr(u32 msr, u64 v)
{
    u32 lo = (u32)v;
    u32 hi = (u32)(v >> 32);
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

/* ---------- Nt* 桩函数（骨架） ---------- */

typedef u64 (*sys_fn)(u64, u64, u64, u64, u64);

static u64 nt_nop(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return 0;
}

static u64 nt_get_pid(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    struct process *p = proc_current();
    return p ? p->pid : 0;
}

static u64 nt_yield(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    /* 独占式 usermode_start()（sched 关闭）里没有别的线程可切：
     * 此时真调 schedule() 会把 CPU 交出去且回不来，用户程序就"卡死"。
     * 并发路径（mp/pe/heap）里 sched 开启，才真正让出时间片。 */
    if (sched_is_enabled()) schedule();
    return 0;
}

extern void kuser_abort_user(void) __attribute__((noreturn));
extern int kuser_clean_exit;

static u64 nt_thread_exit(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    /* 独占式 usermode_start() 里 current 是 kmain 自己，走 thread_exit()
     * 会把自己的线程标 DEAD 再调度，内核就再也回不到命令行。
     * 正确做法是丢弃用户上下文、回到 usermode_run() 的调用点。 */
    if (!sched_is_enabled()) {
        kuser_clean_exit = 1;
        kuser_abort_user();          /* 不返回 */
    }
    thread_exit();
    return 0;
}

static u64 nt_read_file(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)-1;            /* 待 Stage1.3 后续接 VFS */
}

static u64 nt_write_file(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)-1;            /* 只读骨架，写入留后续阶段 */
}

/* 用户态堆边界：用户程序据此算可用堆大小，不需要自己猜常量 */
static u64 nt_heap_base(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    klog("syscall: heap base queried by pid=%u", (u32)(current_thread() && current_thread()->proc ? current_thread()->proc->pid : 0));
    return USER_HEAP_BASE;
}

static u64 nt_heap_limit(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return USER_HEAP_BASE + USER_HEAP_MAX;
}

static u64 nt_pgfault(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)paging_demand_faults();
}

/* 打印一段用户态字符串。来源是不可信的用户地址，先做边界保护。 */
static u64 nt_log(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    const char *s = (const char *)a;
    char buf[160];
    u32 i = 0;

    (void)b; (void)c; (void)d; (void)e;

    if (!s) return (u64)-1;
    /* 拒绝明显越界的地址：用户段限定在 [USER_CODE_VADDR, USER_STACK_TOP) */
    if ((u64)s < USER_CODE_VADDR || (u64)s >= USER_STACK_TOP) return (u64)-1;

    /* 前缀标出 pid/tid：并发进程的日志才会分得清谁是谁 */
    {
        struct process *p = proc_current();
        struct thread *t = current_thread();
        console_printf("[pid=%u tid=%u] ",
                       (u32)(p ? p->pid : 0), (u32)(t ? t->tid : 0));
    }

    while (i < sizeof(buf) - 1) {
        char ch = s[i];
        if (ch == 0) break;
        buf[i++] = ch;
    }
    buf[i] = 0;
    console_puts(buf);
    serial_puts(buf);      /* 串口同步一份，实机取证不用看屏幕 */
    return i;
}

/* ---------- Stage1.8.3：Win32 最小 ABI 的内核实现 ---------- */

/* HANDLE GetStdHandle(DWORD nStdHandle) —— 我们不校验句柄，返回一个小整数占位 */
static u64 nt_w32_getstdhandle(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)b; (void)c; (void)d; (void)e;
    return 0x1000ull + ((u64)(long long)a & 0xFFull);
}

/* BOOL WriteFile(HANDLE, LPCVOID buf, DWORD len, LPDWORD written, LPOVERLAPPED)
 * 语义照 Windows：把用户缓冲区内容写到标准输出，成功返回非 0，
 * 并在 written 指针里回填实际写出的字节数。 */
static u64 nt_w32_writefile(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char buf[256];
    u32 len = (u32)c, i;

    (void)a; (void)e;
    if (!p || !p->pml4 || !b) return 0;
    if (len > sizeof(buf) - 1) len = sizeof(buf) - 1;

    if (win32_uread(p->pml4, b, buf, len) != 0) {
        return 0;
    }
    for (i = 0; i < len; i++) console_putc(buf[i]);
    buf[len] = 0;
    serial_puts(buf);                      /* 串口同步一份，便于取证 */

    if (d) {
        u32 done = len;
        win32_uwrite(p->pml4, d, &done, 4);  /* lpNumberOfBytesWritten */
    }
    return 1;
}

static u64 nt_w32_exitproc(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    return nt_thread_exit(a, b, c, d, e);
}

static u64 nt_w32_sleep(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)b; (void)c; (void)d; (void)e;
    pit_sleep_ms((u32)a);
    return 0;
}

static u64 nt_w32_tickcount(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)pit_ticks() * 10ull;        /* PIT 100Hz -> 10ms/tick */
}

static u64 nt_w32_closehandle(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return 1;                               /* 句柄是假的，关掉总成功 */
}

/* ---------- 路由表 ---------- */

static sys_fn sys_table[] = {
    [SYS_NOP]         = nt_nop,
    [SYS_GET_PID]     = nt_get_pid,
    [SYS_YIELD]       = nt_yield,
    [SYS_THREAD_EXIT] = nt_thread_exit,
    [SYS_READ_FILE]   = nt_read_file,
    [SYS_WRITE_FILE]  = nt_write_file,
    [SYS_LOG]         = nt_log,
    [SYS_HEAP_BASE]   = nt_heap_base,
    [SYS_HEAP_LIMIT]  = nt_heap_limit,
    [SYS_PGFAULT]     = nt_pgfault,
    [SYS_W32_GETSTDHANDLE] = nt_w32_getstdhandle,
    [SYS_W32_WRITEFILE]    = nt_w32_writefile,
    [SYS_W32_EXITPROC]     = nt_w32_exitproc,
    [SYS_W32_SLEEP]        = nt_w32_sleep,
    [SYS_W32_TICKCOUNT]    = nt_w32_tickcount,
    [SYS_W32_GETPID]       = nt_get_pid,
    [SYS_W32_CLOSEHANDLE]  = nt_w32_closehandle,
};

#define SYS_COUNT (sizeof(sys_table) / sizeof(sys_table[0]))

u64 syscall_dispatch(u64 nr, u64 a, u64 b, u64 c, u64 d, u64 e)
{
    if (nr >= SYS_COUNT || sys_table[nr] == 0) return (u64)-1;
    return sys_table[nr](a, b, c, d, e);
}

/* ---------- 初始化 ---------- */

/* SYSCALL 入口用：内核栈顶与用户栈暂存（syscall_entry.S 直接访问） */
u64 g_syscall_kernel_rsp = 0;
u64 g_syscall_user_rsp   = 0;

void syscall_set_kernel_stack(u64 top)
{
    g_syscall_kernel_rsp = top;
}

void syscall_init(void)
{
    u64 efer = rdmsr(0xC0000080);          /* EFER */
    u64 star;

    efer |= 1ULL;                          /* EFER.SCE（系统调用使能） */
    wrmsr(0xC0000080, efer);

    /* FMASK：SYSCALL 进入内核时自动清掉这些标志位
     * bit9=IF（否则内核代码里会来中断）、bit10=DF、bit8=TF */
    wrmsr(0xC0000084, 0x700ULL);

    /* STAR 选择子布局（配合 GDT 顺序：0x08 内核CS/0x10 内核DS
     * 0x18 用户DS/0x20 用户CS）：
     *   [47:32] = SYSCALL 进入后的 CS（SS 自动取 +8）
     *   [63:48] = SYSRET 的基础值，硬件算 CS=base+16、SS=base+8
     * 因此 base=0x10 得到 CS=0x20|3=0x23、SS=0x18|3=0x1B */
    star = ((u64)0x10 << 48) | ((u64)0x08 << 32);
    wrmsr(0xC0000081, star);

    wrmsr(0xC0000082, (u64)syscall_entry); /* LSTAR：64 位入口 */
}
