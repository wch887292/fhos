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
#include "vfs.h"
#include "fs.h"
#include "gfx.h"
#include "keyboard.h"
#include "wincomp.h"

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

/* ---------- Stage1.8.4：fhcrt 后端 ----------
 * fhcrt 跑在用户态，但它要输出的缓冲区、要的堆都在用户地址空间里，
 * 所以这里统一用 win32_uread / paging_map_user_4k 按"当前进程"翻译。 */

/* 输出：把用户缓冲区逐页读出来打到控制台，同时串口留一份。 */
/* 单字符输出：字符按值传（rdi=字符），内核不去读用户内存。 */
static u64 nt_fc_putch(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char one[2];
    (void)b; (void)c; (void)d; (void)e;
    one[0] = (char)(u8)a;
    one[1] = 0;
    console_putc(one[0]);
    serial_puts(one);
    return 1;
}

/* ---------- Stage1.8.6：fhcrt 的文件 I/O 后端 ----------------------------
 * 用户传进来的文件名、缓冲区都在用户地址空间，内核必须先过一遍
 * w_copy（按用户页表翻译成物理地址），不能直接解引用。
 * ---------------------------------------------------------------------- */

static int sc_read_str(u64 *pml4, u64 va, char *out, u32 max)
{
    u32 i;
    if (!va) return -1;
    for (i = 0; i + 1 < max; i++) {
        char c;
        if (win32_uread(pml4, va + i, &c, 1) != 0) return -1;
        out[i] = c;
        if (!c) return 0;
    }
    out[max - 1] = 0;
    return 0;
}

/* Stage2.1：最近一次 fs_* 负错误码（单内核会话；多进程后挪进 PCB/TEB） */
static int g_fs_last_err = 0;

static u64 nt_file_open(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char name[VFS_NAME_MAX + 4];
    int fd;

    (void)c; (void)d; (void)e;
    if (!p || !a) return (u64)-1;
    if (sc_read_str(p->pml4, a, name, sizeof(name)) != 0) return (u64)-1;

    klog("file: open '%s' mode=%u", name, (u32)b);
    fd = vfs_open(name, (u32)(b ? VFS_WRITE : VFS_READ));
    return (fd < 0) ? (u64)-1 : (u64)fd;
}

static u64 nt_file_close(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)b; (void)c; (void)d; (void)e;
    return (vfs_close((int)a) == 0) ? 0 : (u64)-1;
}

static u64 nt_file_read(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u8 tmp[2048];
    u32 total = 0, want = (u32)c;

    (void)d; (void)e;
    if (!p || !b) return (u64)-1;

    while (total < want) {
        u32 n = want - total;
        int r;
        if (n > sizeof(tmp)) n = sizeof(tmp);
        r = vfs_read((int)a, tmp, n);
        if (r <= 0) break;
        if (win32_uwrite(p->pml4, b + total, tmp, (u32)r) != 0) return (u64)-1;
        total += (u32)r;
        if ((u32)r < n) break;
    }
    return (u64)total;
}

/* whence：0 SET / 1 CUR / 2 END。1.8.6 之前这里把所有 whence 都当绝对偏移，
 * 于是 fseek(f, 0, SEEK_END) 被当成"回到开头"，读流追加逻辑会算错起点。 */
static u64 nt_file_seek(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    int fd = (int)a;
    u64 off = b, target = b;

    (void)d; (void)e;
    if ((u32)c == 1u) target = vfs_tell(fd) + off;
    else if ((u32)c == 2u) target = vfs_size(fd) + off;

    if (vfs_seek(fd, target) != 0) return (u64)-1;
    return vfs_tell(fd);
}

/* 整文件覆盖写：FAT32 写路径每次新建/覆盖整个文件，没有随机写，
 * 所以约定"用户态攒够整份内容再一次性落盘"。 */
static u64 nt_file_writeout(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char name[64];
    u32 len = (u32)c;
    u8 *tmp;
    int rc;

    (void)d; (void)e;
    if (!p || !a || !b) return (u64)-1;
    if (len == 0) return 0;
    if (len > PAGE_2M - 4096) return (u64)-2;          /* 单文件上限 */

    if (sc_read_str(p->pml4, a, name, sizeof(name)) != 0) return (u64)-1;

    tmp = (u8 *)pmm_alloc_2m();
    if (!tmp) return (u64)-3;
    memset(tmp, 0, PAGE_2M);

    if (win32_uread(p->pml4, b, tmp, len) != 0) { pmm_free_2m(tmp); return (u64)-1; }

    /* Stage2.1：走 fs 路径层，支持 "DIR/FILE" 与占用/类型错误码 */
    rc = fs_write(name, tmp, len);
    pmm_free_2m(tmp);
    if (rc != FS_OK) g_fs_last_err = rc;
    klog("file: writeout '%s' %u bytes rc=%d", name, (u32)len, rc);
    return (rc == FS_OK) ? (u64)len : (u64)-4;
}

/* 追加写：整段交给 fat32_append_file，不存在就新建。
 * 上限同样是 2MB 中转页（超过就先报错，不半途写）。 */
static u64 nt_file_append(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char name[64];
    u32 len = (u32)c;
    u8 *tmp;
    int rc;

    (void)d; (void)e;
    if (!p || !a || !b) return (u64)-1;
    if (len == 0) return 0;
    if (len > PAGE_2M - 4096) return (u64)-2;
    if (sc_read_str(p->pml4, a, name, sizeof(name)) != 0) return (u64)-1;

    tmp = (u8 *)pmm_alloc_2m();
    if (!tmp) return (u64)-3;
    memset(tmp, 0, PAGE_2M);
    if (win32_uread(p->pml4, b, tmp, len) != 0) { pmm_free_2m(tmp); return (u64)-1; }

    rc = fs_append(name, tmp, len);
    pmm_free_2m(tmp);
    if (rc != FS_OK) g_fs_last_err = rc;
    klog("file: append '%s' %u bytes rc=%d", name, (u32)len, rc);
    return (rc == FS_OK) ? (u64)len : (u64)-4;
}

static u64 nt_file_size(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    struct vnode vn;
    char name[64];
    int rc;

    (void)b; (void)c; (void)d; (void)e;
    if (!p || !a) return (u64)-1;
    if (sc_read_str(p->pml4, a, name, sizeof(name)) != 0) return (u64)-1;
    rc = fs_stat(name, &vn);
    if (rc != FS_OK) { g_fs_last_err = rc; return (u64)-1; }
    return vn.size;
}

/* ---------- Stage2.1：命名空间操作（65-71） ----------
 * 统一 ABI：成功返回 0；失败返回 (u64)-1，并把 fs_* 负错误码记入
 * g_fs_last_err，用户态用 SYS_FS_LASTERR 取，再映射成 Win32 GetLastError。
 *
 * TODO(进程化)：当前错误码是内核全局单份；用户态 PE 串行执行所以成立，
 * 多进程并发后应挪进 struct process（或线程 TEB）。 */

static u64 fs_path1(u64 va, char *buf, u32 sz)
{
    struct process *p = proc_current();
    if (!p || !va) return -1;
    return sc_read_str(p->pml4, va, buf, sz);
}

static u64 fs_done(int rc)
{
    if (rc == FS_OK) { g_fs_last_err = 0; return 0; }
    g_fs_last_err = rc;
    return (u64)-1;
}

static u64 nt_fs_mkdir(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char path[64];
    (void)b; (void)c; (void)d; (void)e;
    if (fs_path1(a, path, sizeof(path)) != 0) return (u64)-1;
    return fs_done(fs_mkdir(path));
}

static u64 nt_fs_rmdir(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char path[64];
    (void)b; (void)c; (void)d; (void)e;
    if (fs_path1(a, path, sizeof(path)) != 0) return (u64)-1;
    return fs_done(fs_rmdir(path));
}

static u64 nt_fs_unlink(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char path[64];
    (void)b; (void)c; (void)d; (void)e;
    if (fs_path1(a, path, sizeof(path)) != 0) return (u64)-1;
    return fs_done(fs_unlink(path));
}

static u64 nt_fs_rename(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char oldp[64], newp[64];
    struct process *p = proc_current();
    (void)c; (void)d; (void)e;
    if (!p || !a || !b) return (u64)-1;
    if (sc_read_str(p->pml4, a, oldp, sizeof(oldp)) != 0) return (u64)-1;
    if (sc_read_str(p->pml4, b, newp, sizeof(newp)) != 0) return (u64)-1;
    return fs_done(fs_rename(oldp, newp));
}

static u64 nt_fs_truncate(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char path[64];
    (void)c; (void)d; (void)e;
    if (fs_path1(a, path, sizeof(path)) != 0) return (u64)-1;
    return fs_done(fs_truncate(path, (u64)b));
}

static u64 nt_fs_chdir(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    char path[64];
    (void)b; (void)c; (void)d; (void)e;
    if (fs_path1(a, path, sizeof(path)) != 0) return (u64)-1;
    return fs_done(fs_chdir(path));
}

/* 按已打开 fd 截断（Win32 SetEndOfFile 语义：句柄保持打开） */
static u64 nt_fs_ftruncate(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)c; (void)d; (void)e;
    return fs_done(fs_ftruncate((int)a, (u64)b));
}

static u64 nt_fs_lasterr(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)(long long)g_fs_last_err;   /* 负数按 64 位补码返回 */
}

/* ---------- Stage2.2b：用户态输入消息 ----------
 * 非阻塞取一个原始键盘事件并拷贝到用户定长结构。GUI PE 独占图形模式时
 * 没有 wm_poll 消费键盘队列，事件由 IRQ1 入队、在这里被 PE 取走。
 * 返回 1=有事件，0=队列空，(u64)-1=参数/地址错误。 */
/* 取一个键盘事件并回拷用户缓冲。
 * 返回 1=已拷回事件，0=队列空，-1=参数/地址错误。 */
static int input_fetch(struct process *p, u64 dst, u64 size)
{
    struct kbd_event ke;
    struct fhos_input_msg m;

    if (!p || !p->pml4 || dst == 0 || size < sizeof(m)) return -1;
    if (!keyboard_poll_event(&ke)) return 0;

    memset(&m, 0, sizeof(m));
    m.type  = ke.pressed ? 1u : 2u;   /* 1=按下 2=松开 */
    m.key   = (u32)(unsigned char)ke.ch;
    m.sc    = ke.sc;
    m.flags = (u32)(ke.shift ? 1u : 0) | (ke.ctrl ? 2u : 0) |
              (ke.alt ? 4u : 0) | (ke.ext ? 8u : 0);
    m.x = 0; m.y = 0;                 /* 鼠标消息留下一刀 */

    if (win32_uwrite(p->pml4, dst, &m, sizeof(m)) != 0) return -1;
    return 1;
}

static u64 nt_input_poll(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)c; (void)d; (void)e;
    return (u64)(long long)input_fetch(proc_current(), a, b);
}

/* Stage2.2c：等待输入。timeout_ms=0 等价非阻塞；否则以 10ms 粒度
 * 睡眠（pit_sleep_ms 内部 hlt，键盘/时钟中断可唤醒），取到事件返回 1，
 * 超时返回 0。不触碰线程就绪链表，避免重入调度器。 */
static u64 nt_input_wait(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 timeout = (u32)c;
    u32 waited = 0;
    int r;

    (void)d; (void)e;
    if (timeout > 60000u) timeout = 60000u;   /* 单次最多等 60s，防溢出 */

    for (;;) {
        r = input_fetch(p, a, b);
        if (r != 0) return (u64)(long long)r;   /* 1 或 -1 */
        if (timeout == 0 || waited >= timeout) return 0;
        /* int80 经中断门进入时 IF=0；睡眠前必须开中断，否则 hlt 等不到
         * PIT 滴答（ticks 不增长）和键盘 IRQ，会永久停住。 */
        __asm__ volatile("sti");
        pit_sleep_ms(10);
        waited += 10u;
    }
}

/* ---------- Stage1.8.7：目录遍历 ----------
 * 用户态结构（fhcrt 与 Win32 层共用）：
 *   struct fdir_raw { u32 attr; u32 size; char name[64]; }   // 72 字节
 * 内核不持有目录游标，序号由用户态递增，进程退出不会泄漏内核资源。 */
struct fdir_raw {
    u32  attr;
    u32  size;
    char name[64];
};

static u64 nt_dir_entry(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    struct vnode vn;
    struct fdir_raw r;
    int rc;

    (void)c; (void)d; (void)e;
    if (!p || !b) return (u64)-1;

    rc = fat32_dir_entry(fat32_root_cluster(), (u32)a, &vn);
    if (rc != 0) return (u64)(rc > 0 ? 1 : -1);      /* 1=结束 / -1=错 */

    memset(&r, 0, sizeof(r));
    r.attr = (vn.type == VNODE_DIR) ? 0x10u : 0x20u;
    r.size = (u32)vn.size;
    {
        u32 i;
        for (i = 0; i < sizeof(r.name) - 1 && vn.name[i]; i++) r.name[i] = vn.name[i];
        r.name[i] = 0;
    }
    if (win32_uwrite(p->pml4, b, &r, sizeof(r)) != 0) return (u64)-1;
    return 0;
}

/* ---------- Stage1.8.7：Win32 FindFirstFileA / FindNextFileA ----------
 * 句柄是内核里的小槽位号（每进程共享一张表，进程退出时由 umsched 清）。
 * 只做模式匹配 + 填 WIN32_FIND_DATAA，不做时间戳、不做长文件名。 */
#define FIND_SLOTS 8

struct find_slot {
    int  used;
    u32  idx;
    u32  pid;
    char pat[VFS_NAME_MAX];
};

static struct find_slot g_find[FIND_SLOTS];

/* WIN32_FIND_DATAA 关键偏移 */
#define FD_ATTR_OFF 0x00
#define FD_NAME_OFF 0x04        /* cFileName[260] */
#define FD_ALT_OFF  0x108       /* cAlternateFileName[14] */
#define FD_SZHI_OFF 0x20        /* nFileSizeHigh */
#define FD_SZLO_OFF 0x24        /* nFileSizeLow  */
#define FD_SIZE     0x140

static void find_fill(u64 *pml4, u64 dst, const struct vnode *vn)
{
    u8 buf[FD_SIZE];
    u32 i;

    memset(buf, 0, sizeof(buf));
    *(u32 *)(buf + FD_ATTR_OFF) = (vn->type == VNODE_DIR) ? 0x10u : 0x20u;
    *(u32 *)(buf + FD_SZHI_OFF) = (u32)(vn->size >> 32);
    *(u32 *)(buf + FD_SZLO_OFF) = (u32)(vn->size & 0xFFFFFFFFu);
    for (i = 0; i < 259 && vn->name[i]; i++) buf[FD_NAME_OFF + i] = (u8)vn->name[i];
    win32_uwrite(pml4, dst, buf, sizeof(buf));
}

/* 从 idx 起找下一个匹配项；找到就回填并推进 idx */
static int find_next_match(u64 *pml4, struct find_slot *sl, u64 dst)
{
    struct vnode vn;
    u32 guard = 0;

    while (guard++ < 4096) {
        int rc = fat32_dir_entry(fat32_root_cluster(), sl->idx, &vn);
        sl->idx++;
        if (rc != 0) return (rc > 0) ? 0 : -1;
        /* 通配符里混了路径就直接忽略路径部分（只支持根目录） */
        if (!fat32_match(sl->pat, vn.name)) continue;
        find_fill(pml4, dst, &vn);
        return 1;
    }
    return 0;
}

static u64 nt_w32_findfirst(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char path[VFS_NAME_MAX + 8], pat[VFS_NAME_MAX];
    u32 i, k = 0, slot = FIND_SLOTS;
    (void)c; (void)d; (void)e;

    if (!p || !a || !b) return (u64)-1;
    if (sc_read_str(p->pml4, a, path, sizeof(path)) != 0) return (u64)-1;

    /* 取文件名部分："*.TXT" / ".\*" / "/" 都归一成模式串 */
    {
        u32 start = 0;
        for (i = 0; path[i]; i++)
            if (path[i] == '\\' || path[i] == '/' || path[i] == ':') start = i + 1;
        for (i = start; path[i] && k + 1 < sizeof(pat); i++) pat[k++] = path[i];
        pat[k] = 0;
        if (k == 0) { pat[0] = '*'; pat[1] = 0; }
    }

    for (i = 0; i < FIND_SLOTS; i++) if (!g_find[i].used) { slot = i; break; }
    if (slot == FIND_SLOTS) return (u64)-1;

    g_find[slot].used = 1;
    g_find[slot].idx  = 0;
    g_find[slot].pid  = p->pid;
    memset(g_find[slot].pat, 0, sizeof(g_find[slot].pat));
    for (i = 0; i + 1 < sizeof(g_find[slot].pat) && pat[i]; i++)
        g_find[slot].pat[i] = pat[i];

    if (find_next_match(p->pml4, &g_find[slot], b) != 1) {
        g_find[slot].used = 0;
        return (u64)-1;
    }
    klog("find: pattern '%s' -> handle %u", g_find[slot].pat, slot);
    return (u64)slot;
}

static u64 nt_w32_findnext(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 slot = (u32)a;
    (void)c; (void)d; (void)e;

    if (!p || !b) return 0;
    if (slot >= FIND_SLOTS || !g_find[slot].used) return 0;
    return (find_next_match(p->pml4, &g_find[slot], b) == 1) ? 1 : 0;
}

static u64 nt_w32_findclose(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    u32 slot = (u32)a;
    (void)b; (void)c; (void)d; (void)e;
    if (slot >= FIND_SLOTS) return 0;
    g_find[slot].used = 0;
    return 1;
}

/* GetFileAttributesA：mingw 的 opendir/statt 先问"这个路径是不是目录"。
 * Fhzfhos 只有根目录，所以 "" "." "\\" "/" 这类根路径必须先回 0x10，
 * 否则 opendir 在真正调 FindFirstFile 之前就返回 NULL（1.8.7 实机首跑就撞在这）。 */
static u64 nt_w32_getfileattr(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    struct vnode vn;
    char name[VFS_NAME_MAX + 4];
    char fn[VFS_NAME_MAX + 4];
    u32 i, k = 0;

    (void)b; (void)c; (void)d; (void)e;
    if (!p) return (u64)-1;
    name[0] = 0;
    if (a && sc_read_str(p->pml4, a, name, sizeof(name)) != 0) return (u64)-1;

    /* 去掉设备前缀与目录部分，只留文件名 */
    for (i = 0; name[i]; i++)
        if (name[i] == '\\' || name[i] == '/' || name[i] == ':') k = i + 1;
    for (i = 0; name[k + i] && i + 1 < sizeof(fn); i++) fn[i] = name[k + i];
    fn[i] = 0;
    if (!fn[0] || (fn[0] == '.' && !fn[1])) return 0x10u;      /* 根 */

    if (fat32_lookup(fat32_root_cluster(), fn, &vn) != 0) return (u64)-1;
    return (vn.type == VNODE_DIR) ? 0x10u : 0x20u;
}

void win32_find_reset(u32 pid)
{
    u32 i;
    for (i = 0; i < FIND_SLOTS; i++)
        if (g_find[i].used && g_find[i].pid == pid) g_find[i].used = 0;
}

/* ============================================================
 * Stage1.8.9：最小 GDI/USER32 后端
 *
 * 不做窗口管理器：HDC 直接对应内核线性帧缓冲这一块“主画布”，
 * 画刷句柄里编码 COLORREF，TextOut 走内核 8x16 点阵字库。
 * COLORREF 是 0x00BBGGRR，而 gfx 用 0x00RRGGBB，边界处交换 R/B。
 * ============================================================ */

#define GDI_HDC_MAGIC    1u
#define GDI_BRUSH_MAGIC  0x47000000u   /* 高 8 位 'G'；低 24 位必须留给 COLORREF */
#define GDI_TEXT_MAX     256u
#define GDI_BK_TRANSPARENT 1
#define GDI_BK_OPAQUE      2

struct gdi_state {
    u32 pid;
    u32 text_color;    /* 存 Windows COLORREF */
    u32 bk_color;
    u32 bk_mode;
};
static struct gdi_state g_gdi = {
    0, 0x00000000u, 0x00FFFFFFu, GDI_BK_OPAQUE
};

static u32 colorref_to_rgb(u32 c)
{
    u32 r = c & 0xFFu;
    u32 g = (c >> 8) & 0xFFu;
    u32 b = (c >> 16) & 0xFFu;
    return (r << 16) | (g << 8) | b;
}

/* 每个 PE 进程首次调 GDI 时恢复一套干净的 DC 文字状态。 */
static void gdi_attach(struct process *p)
{
    u32 pid = p ? p->pid : 0;
    if (g_gdi.pid != pid) {
        g_gdi.pid = pid;
        g_gdi.text_color = 0x00000000u;
        g_gdi.bk_color   = 0x00FFFFFFu;
        g_gdi.bk_mode    = GDI_BK_OPAQUE;
    }
    if (!gfx_ready())
        gfx_init();          /* 懒 modeset：第一个 GUI 调用才离开文本模式 */
}

void sys_gdi_reset(u32 pid)
{
    if (g_gdi.pid == pid)
        g_gdi.pid = 0;
    wincomp_release(pid);
}

/* Stage2.2f1b：kmain 在 PE 窗口会话前后开关窗口合成重定向。 */
void sys_gdi_set_window_mode(int on)
{
    wincomp_set_enabled(on);
    if (!on)
        wincomp_release(g_gdi.pid);
}

static u64 nt_gdi_getdc(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    (void)a; (void)b; (void)c; (void)d; (void)e;
    if (!p) return 0;
    gdi_attach(p);
    return GDI_HDC_MAGIC;
}

static u64 nt_gdi_releasedc(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    (void)a; (void)b; (void)c; (void)d; (void)e;
    /* Stage2.2f1b：PE 一帧结束（GetDC...ReleaseDC）时把窗口表面合成上屏。 */
    if (p && wincomp_enabled())
        wincomp_present(p->pid, p->name);
    return 1;
}

static u64 nt_gdi_createbrush(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)b; (void)c; (void)d; (void)e;
    /* 低 24 位保留 COLORREF，高 16 位打标记，FillRect 时辨认。 */
    return (u64)(GDI_BRUSH_MAGIC | ((u32)a & 0x00FFFFFFu));
}

static u64 nt_gdi_fillrect(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    s32 rc[4];
    s32 x, y, w, h;
    u32 colorref;

    (void)d; (void)e;
    if (!p || !p->pml4 || a != GDI_HDC_MAGIC || b == 0) {
        klog("gdi: FillRect reject p=%d hdc=0x%x rect=0x%x", !!p, (u32)a, (u32)b);
        return 0;
    }
    gdi_attach(p);

    if (win32_uread(p->pml4, b, rc, sizeof(rc)) != 0) {
        klog("gdi: FillRect bad RECT ptr=0x%x", (u32)b);
        return 0;
    }
    x = rc[0]; y = rc[1];
    w = rc[2] - rc[0];
    h = rc[3] - rc[1];
    if (w <= 0 || h <= 0) return 1;

    if (((u32)c & 0xFF000000u) == GDI_BRUSH_MAGIC)
        colorref = (u32)c & 0x00FFFFFFu;
    else
        colorref = 0x00C0C0C0u;       /* 无法识别的画刷用灰，不假装成功 */

    {
        u32 rgb = colorref_to_rgb(colorref);
        struct surf *ws = wincomp_enabled() ? wincomp_surface(p->pid) : NULL;
        if (ws)
            surf_fill_rect(ws, x, y, w, h, rgb);   /* 客户区坐标 + 裁剪 */
        else
            gfx_fill_rect(x, y, w, h, rgb);
    }
    return 1;
}

static u64 nt_gdi_settextcolor(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 old;
    (void)c; (void)d; (void)e;
    if (!p || a != GDI_HDC_MAGIC) return 0xFFFFFFFFu;
    gdi_attach(p);
    old = g_gdi.text_color;
    g_gdi.text_color = (u32)b & 0x00FFFFFFu;
    return old;
}

static u64 nt_gdi_setbkcolor(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 old;
    (void)c; (void)d; (void)e;
    if (!p || a != GDI_HDC_MAGIC) return 0xFFFFFFFFu;
    gdi_attach(p);
    old = g_gdi.bk_color;
    g_gdi.bk_color = (u32)b & 0x00FFFFFFu;
    return old;
}

static u64 nt_gdi_setbkmode(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 old;
    (void)c; (void)d; (void)e;
    if (!p || a != GDI_HDC_MAGIC) return 0;
    gdi_attach(p);
    old = g_gdi.bk_mode;
    g_gdi.bk_mode = ((u32)b == GDI_BK_TRANSPARENT)
                  ? GDI_BK_TRANSPARENT : GDI_BK_OPAQUE;
    return old;
}

static u64 nt_gdi_textout(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char text[GDI_TEXT_MAX];
    u32 fg, bg;

    (void)e;
    if (!p || !p->pml4 || a != GDI_HDC_MAGIC || d == 0) return 0;
    gdi_attach(p);

    /* TextOutA 的 cchText 可能是精确长度，但字符串字面量都带 NUL；
     * 这里按 NUL 拷贝并截断到上限，足够当前 ABI 子集。 */
    if (sc_read_str(p->pml4, d, text, sizeof(text)) != 0) return 0;

    fg = colorref_to_rgb(g_gdi.text_color);
    if (g_gdi.bk_mode == GDI_BK_TRANSPARENT)
        bg = SURF_TRANSPARENT;
    else
        bg = colorref_to_rgb(g_gdi.bk_color);

    {
        struct surf *ws = wincomp_enabled() ? wincomp_surface(p->pid) : NULL;
        if (ws)
            surf_text(ws, (s32)b, (s32)c, text, fg, bg);
        else
            gfx_text((s32)b, (s32)c, text, fg,
                     g_gdi.bk_mode == GDI_BK_TRANSPARENT ? GFX_TRANSPARENT : bg);
    }
    return 1;
}

static u64 nt_fc_write(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    char buf[512];
    u64 va = a, left = b;
    u64 done = 0;

    (void)c; (void)d; (void)e;
    if (!p || !p->pml4) return (u64)-1;

    while (left) {
        u32 n = (left > sizeof(buf)) ? (u32)sizeof(buf) : (u32)left;
        u32 i;
        if (win32_uread(p->pml4, va, buf, n) != 0) return done ? done : (u64)-1;
        for (i = 0; i < n; i++) console_putc(buf[i]);
        buf[n < sizeof(buf) ? n : sizeof(buf) - 1] = 0;
        serial_puts(buf);
        va += n; left -= n; done += n;
    }
    return done;
}

/* 堆：每进程一段独立区域，按 4KB 向上取整，申请到就当场映射并清零。
 * 用 pid 选槽，避免两个进程抢同一个指针。 */
#define FC_BRK_SLOTS  8
#define FC_BRK_BASE   0x0000008060000000ULL
#define FC_BRK_STRIDE 0x0000000002000000ULL     /* 每进程 32MB 上限 */

static u64 g_fc_brk[FC_BRK_SLOTS];

static u64 nt_fc_brk(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    struct process *p = proc_current();
    u32 slot;
    u64 base, need, start, v;

    (void)b; (void)c; (void)d; (void)e;
    if (!p || !p->pml4 || a == 0) return 0;

    slot = p->pid % FC_BRK_SLOTS;
    base = FC_BRK_BASE + (u64)slot * FC_BRK_STRIDE;
    if (!g_fc_brk[slot]) g_fc_brk[slot] = base;

    need  = (a + 0xFFFu) & ~0xFFFULL;
    start = g_fc_brk[slot];
    if (start + need > base + FC_BRK_STRIDE) {
        klog("fcrt: heap exhausted pid=%u", p->pid);
        return 0;
    }

    for (v = start; v < start + need; v += 4096u) {
        void *pg = pmm_alloc_page();
        if (!pg) return 0;
        memset(pg, 0, 4096);
        if (paging_map_user_4k(p->pml4, v, (u64)pg, 0x002u) != 0) {
            pmm_free_page(pg);
            return 0;
        }
    }
    g_fc_brk[slot] = start + need;
    return start;
}

static u64 nt_fc_exit(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    return nt_thread_exit(a, b, c, d, e);
}

static u64 nt_fc_ticks(u64 a, u64 b, u64 c, u64 d, u64 e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return (u64)pit_ticks() * 10ull;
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
    [SYS_FC_WRITE]         = nt_fc_write,
    [SYS_FC_BRK]           = nt_fc_brk,
    [SYS_FC_EXIT]          = nt_fc_exit,
    [SYS_FC_TICKS]         = nt_fc_ticks,
    [SYS_FC_PUTCH]         = nt_fc_putch,
    [SYS_FILE_OPEN]        = nt_file_open,
    [SYS_FILE_CLOSE]       = nt_file_close,
    [SYS_FILE_READ]        = nt_file_read,
    [SYS_FILE_SEEK]        = nt_file_seek,
    [SYS_FILE_WRITEOUT]    = nt_file_writeout,
    [SYS_FILE_APPEND]      = nt_file_append,
    [SYS_FILE_SIZE]        = nt_file_size,
    [SYS_DIR_ENTRY]        = nt_dir_entry,
    [SYS_W32_FINDFIRST]    = nt_w32_findfirst,
    [SYS_W32_FINDNEXT]     = nt_w32_findnext,
    [SYS_W32_FINDCLOSE]    = nt_w32_findclose,
    [SYS_W32_GETFILEATTR]  = nt_w32_getfileattr,
    [SYS_GDI_GETDC]        = nt_gdi_getdc,
    [SYS_GDI_RELEASEDC]    = nt_gdi_releasedc,
    [SYS_GDI_CREATEBRUSH]  = nt_gdi_createbrush,
    [SYS_GDI_FILLRECT]     = nt_gdi_fillrect,
    [SYS_GDI_SETTEXTCOLOR] = nt_gdi_settextcolor,
    [SYS_GDI_SETBKMODE]    = nt_gdi_setbkmode,
    [SYS_GDI_TEXTOUT]      = nt_gdi_textout,
    [SYS_GDI_SETBKCOLOR]   = nt_gdi_setbkcolor,
    [SYS_FS_MKDIR]         = nt_fs_mkdir,
    [SYS_FS_RMDIR]         = nt_fs_rmdir,
    [SYS_FS_UNLINK]        = nt_fs_unlink,
    [SYS_FS_RENAME]        = nt_fs_rename,
    [SYS_FS_TRUNCATE]      = nt_fs_truncate,
    [SYS_FS_CHDIR]         = nt_fs_chdir,
    [SYS_FS_LASTERR]       = nt_fs_lasterr,
    [SYS_FS_FTRUNCATE]     = nt_fs_ftruncate,
    [SYS_INPUT_POLL]       = nt_input_poll,
    [SYS_INPUT_WAIT]       = nt_input_wait,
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
