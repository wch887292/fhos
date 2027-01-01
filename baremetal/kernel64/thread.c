/* ============================================================
 * Fhzfhos 线程控制块与轮转调度
 * - 静态 TCB 池（freestanding 无动态堆）
 * - 每线程一个内核栈，上下文由 switch_to 保存/恢复
 * - 就绪链表轮转；时间片由 PIT 时钟片递减，用完重调度
 * - 支持阻塞 / 唤醒
 * ============================================================ */

#include "thread.h"
#include "proc.h"
#include "syscall.h"

/* 写 MSR（syscall.c 里的那份是 static，这里要独立一份） */
/* 回 ring3 前要恢复的 GS 基址。长模式下 movw %gs 会用 GDT 描述符的 base(0)
 * 覆盖 IA32_GS_BASE，所以 wrmsr 必须放在设置段选择子之后，只能由汇编在
 * iretq 前一步做，C 侧只负责把值算好放在这里。 */
u64 g_user_gs_base = 0;

static void sched_wrmsr(u32 msr, u64 v)
{
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((u32)v), "d"((u32)(v >> 32)));
}

extern void user_thread_stub(void);
extern void umsched_thread_died(void);

#define MAX_THREADS 16
#define SLICE_TICKS 10                 /* 每线程默认时间片（100Hz 下 100ms） */

static struct thread thread_pool[MAX_THREADS];
static u64 next_tid = 1;

static struct thread *ready_head = NULL;
static struct thread *current = NULL;
static int sched_enabled = 1;

void sched_set_enabled(int on)
{
    sched_enabled = on;
}

int sched_is_enabled(void)
{
    return sched_enabled;
}

/* ---------- 就绪链表 ---------- */

static void list_add_tail(struct thread *t)
{
    if (!ready_head) {
        ready_head = t;
        t->next = t;
        t->prev = t;
    } else {
        struct thread *tail = ready_head->prev;
        tail->next = t;
        t->prev = tail;
        t->next = ready_head;
        ready_head->prev = t;
    }
}

static void list_remove(struct thread *t)
{
    if (!t->next && !t->prev) return;              /* 已摘过 */

    if (t->next == t) {
        ready_head = NULL;
        t->next = t->prev = NULL;
        return;
    }
    /* 先修正轮转起点，再把 t 摘出去：否则 ready_head 会指向一个
     * next/prev 已被清空（NULL）的已死线程，后续调度会把 CPU 切给死线程 */
    if (ready_head == t) ready_head = t->next;
    t->prev->next = t->next;
    t->next->prev = t->prev;
    t->next = t->prev = NULL;
}

struct thread *current_thread(void)
{
    return current;
}

/* ---------- 线程创建 ---------- */

/* 构造新线程初始栈帧：返回地址 = 线程入口函数 */
static void setup_initial_stack(struct thread *t, void (*entry)(void))
{
    u64 *sp = (u64 *)(t->stack_base + t->stack_size);

    /* switch_to 会先 pop 6 个被调用者保存寄存器，再 ret。
     * 新建线程的栈必须把这 6 个槽位一起摆好，否则 ret 取到垃圾地址
     * （首次切到 kernel 线程时必现三重故障）。 */
    /* 内存由低到高必须排成：6 个被调用者保存寄存器 → 入口地址。
     * switch_to 先 pop 6 个（r15..rbp），再 ret 取入口地址；
     * 反过来的话 ret 会取到 0，直接跳空地址异常。 */
    sp -= 7;
    sp[0] = sp[1] = sp[2] = sp[3] = sp[4] = sp[5] = 0;
    sp[6] = (u64)entry;
    t->rsp = sp;
}

struct thread *thread_create(struct process *proc, void (*entry)(void),
                             const char *name)
{
    int i;
    struct thread *t = NULL;

    for (i = 0; i < MAX_THREADS; i++) {
        if (thread_pool[i].tid == 0 || thread_pool[i].state == THREAD_DEAD) {
            t = &thread_pool[i];
            break;
        }
    }
    if (!t) return NULL;

    void *stack = pmm_alloc_pages(KERNEL_STACK_PAGES);
    if (!stack) return NULL;

    t->tid = next_tid++;
    t->state = THREAD_READY;
    t->stack_base = (u64)stack;
    t->stack_size = KERNEL_STACK_SIZE;
    t->kstack_top = (u64)stack + KERNEL_STACK_SIZE;
    t->cr3 = 0;                 /* 内核线程跑在内核地址空间 */
    t->is_user = 0;
    t->rsp = NULL;
    t->proc = proc;
    t->prio = 0;
    t->slice = SLICE_TICKS;
    t->next = t->prev = NULL;

    memset(t->name, 0, sizeof(t->name));
    if (name) {
        u64 n = strlen(name);
        if (n >= THREAD_NAME_MAX) n = THREAD_NAME_MAX - 1;
        memcpy(t->name, name, n);
    }

    t->r15 = t->r14 = t->r13 = t->r12 = 0;
    t->r11 = t->r10 = t->r9  = t->r8  = 0;
    t->rdi = t->rsi = t->rbp = t->rbx = 0;
    t->rdx = t->rcx = t->rax = 0;

    if (proc) proc_add_thread(proc, t);
    setup_initial_stack(t, entry);
    list_add_tail(t);
    return t;
}

/* ring3 用户线程：在自有内核栈上摆 iretq 帧。
 * 栈布局（低 -> 高）：r15 r14 r13 r12 rbx rbp | user_thread_stub | rip cs rflags rsp ss
 * switch_to 弹出 6 个寄存器后 ret 落到 user_thread_stub，由它 iretq。 */
struct thread *thread_create_user(struct process *proc, u64 entry, u64 user_rsp,
                                  const char *name)
{
    struct thread *t;
    u64 *sp;

    t = thread_create(proc, NULL, name);   /* 复用池/栈/命名逻辑 */
    if (!t) return NULL;

    t->is_user = 1;
    t->cr3 = (u64)(proc ? (u64)proc->pml4 : 0);

    sp = (u64 *)t->kstack_top;
    *--sp = 0x1B;                       /* SS = 用户数据段 | RPL3 */
    *--sp = user_rsp;                   /* 用户 RSP */
    *--sp = 0x202;                      /* RFLAGS: IF=1 */
    *--sp = 0x23;                       /* CS = 用户代码段 | RPL3 */
    *--sp = entry;                      /* RIP */
    *--sp = (u64)user_thread_stub;      /* switch_to 的 ret 目标 */
    *--sp = 0;                          /* rbp */
    *--sp = 0;                          /* rbx */
    *--sp = 0;                          /* r12 */
    *--sp = 0;                          /* r13 */
    *--sp = 0;                          /* r14 */
    *--sp = 0;                          /* r15（最先被 pop） */
    t->rsp = sp;
    return t;
}

/* 把已经跑着的上下文（kmain 主流程）纳入调度：
 * 第一次 sched_switch 会把它当前 rsp 存进 t->rsp，之后再切回来就接着跑。 */
void sched_adopt(struct thread *t)
{
    if (!t) return;
    current = t;
    t->state = THREAD_RUNNING;
    list_add_tail(t);
}

/* ---------- kmain 主流程的 TCB ----------
 * kmain 不是 thread_create 出来的，但也必须是个"合法线程"，否则调度器
 * 第一次切走就回不来。这里把它收进调度器内部管理，并额外提供
 * sched_resync_main()：命令等待循环每轮都把 kmain 上下文拉回干净状态，
 * 不再依赖一个可能被别处写坏的静态结构体（Stage1.8.2 就绪链表损坏的修法）。 */

static struct thread kmain_thread;
static int kmain_registered = 0;

static int list_contains(struct thread *t)
{
    struct thread *p;
    int n = 0;

    if (!ready_head || !t) return 0;
    p = ready_head;
    while (p && n <= MAX_THREADS + 2) {
        if (p == t) return 1;
        p = p->next;
        if (p == ready_head) break;
        n++;
    }
    return 0;
}

struct thread *sched_main_thread(void)
{
    return kmain_registered ? &kmain_thread : NULL;
}

struct thread *sched_register_main(void)
{
    struct thread *m = &kmain_thread;

    if (kmain_registered) return m;

    memset(m, 0, sizeof(*m));
    m->tid = 0xFFFFFFFFu;                 /* 不占线程池槽位 */
    m->state = THREAD_RUNNING;
    m->cr3 = 0;                           /* 0 = 内核地址空间 */
    m->kstack_top = tss_get_rsp0();
    m->slice = 0xFFFFFFFFu;
    m->is_user = 0;
    memcpy(m->name, "kmain", 6);

    kmain_registered = 1;
    if (!current) current = m;
    if (!list_contains(m)) list_add_tail(m);
    return m;
}

/* 只允许在 kmain 自己的栈上调用（命令等待循环里）。
 * 语义：让"现在跑的就是 kmain"，并保证它在就绪链表里、CR3 是内核页表。 */
void sched_resync_main(void)
{
    struct thread *m = sched_register_main();

    m->state = THREAD_RUNNING;
    m->slice = 0xFFFFFFFFu;
    m->cr3 = 0;
    m->is_user = 0;
    if (m->name[0] == '\0') memcpy(m->name, "kmain", 6);
    if (!list_contains(m)) list_add_tail(m);
    if (current != m) current = m;

    if (m->kstack_top) {
        tss_set_rsp0(m->kstack_top);
        syscall_set_kernel_stack(m->kstack_top);
    }
    paging_reload_cr3();
}

void thread_exit(void)
{
    if (current) {
        int was_user = current->is_user;
        current->state = THREAD_DEAD;
        list_remove(current);
        if (was_user) umsched_thread_died();   /* 唤醒等待全部退出的 kmain */
    }
    schedule();
    for (;;) hlt();
}

/* 阻塞当前线程（移出就绪链表，等待唤醒） */
void thread_block(void)
{
    if (!current) return;
    current->state = THREAD_BLOCKED;
    list_remove(current);
    schedule();
}

/* 唤醒一个阻塞线程，放回就绪链表 */
void thread_wakeup(struct thread *t)
{
    if (!t || t->state != THREAD_BLOCKED) return;
    t->state = THREAD_READY;
    list_add_tail(t);
}

/* ---------- 调度 ---------- */

extern void switch_to(struct thread *prev, struct thread *next);

/* 当前 CR3（物理地址），切换时用来判断是否真需要写 */
static u64 active_cr3 = 0;
static u32 cr3_switch_count = 0;

u32 sched_cr3_switches(void) { return cr3_switch_count; }

/* 上下文切换的真实入口：先把地址空间和内核栈换好，再切寄存器。
 * 内核线程 cr3==0，统一落到内核 PML4；用户线程落到自己进程的表。
 * 内核低 8GB 身份映射共享，换 CR3 后内核代码/栈/堆依然可访问。 */
static void sched_switch(struct thread *prev, struct thread *next)
{
    u64 want = next->cr3 ? next->cr3 : paging_kernel_pml4();

    if (want != active_cr3) {
        paging_switch_cr3((u64 *)want);
        active_cr3 = want;
        cr3_switch_count++;
        if (next->is_user || (prev && prev->is_user))
            klog("sched: switch %s(tid=%u) -> %s(tid=%u) cr3=0x%x",
                 prev ? prev->name : "boot", prev ? (u32)prev->tid : 0u,
                 next->name, (u32)next->tid, (u32)want);
    }

    /* ring3 -> ring0 落在目标线程自己的内核栈上 */
    if (next->kstack_top) {
        tss_set_rsp0(next->kstack_top);
        syscall_set_kernel_stack(next->kstack_top);
    }
    /* current 必须在这里就指到目标线程：scheduler_tick() 靠 current->slice
     * 递减来触发重调度，idle 若沿用旧的 current，就永远扣的是别人的时间片，
     * tick 再也轮不到别人（表现为系统停住但时钟还在跑）。 */
    current = next;
    /* proc_current() 必须跟着线程走：之前只在 sched_init() 里设过一次，
     * 切到用户线程时仍返回 kmain 的进程，导致内核里按"当前进程"取
     * pml4 的地方（如 Win32 WriteFile 读用户缓冲区）拿到别人的页表，
     * 表现为合法的用户地址读不到，Win32 API 静默返回失败。 */
    if (next->proc) {
        proc_set_current(next->proc);
        g_user_gs_base = next->proc->teb;
        /* Stage1.8.4：GS 基址是 MSR，不随 CR3 走，必须跟着进程一起切。
         * 用户态靠它访问 TEB（%gs:0x30 就是 TEB.Self）。 */
        sched_wrmsr(0xC0000101u, next->proc->teb);
    } else {
        g_user_gs_base = 0;
        sched_wrmsr(0xC0000101u, 0);
    }
    switch_to(prev, next);
}

void schedule(void)
{
    struct thread *next;

    if (!current) {
        if (ready_head) {
            next = ready_head;
            current = next;
            next->state = THREAD_RUNNING;
            next->slice = SLICE_TICKS;
            sched_switch(NULL, next);
        }
        return;
    }

    next = ready_head;
    /* 防御：轮转起点不该是已死线程 */
    if (next && next->state == THREAD_DEAD) { ready_head = next->next; next = ready_head; }
    if (!next) return;
    if (next == current) {
        next = current->next;
        if (!next || next == current) {          /* 就绪队列只有自己 */
            current->state = THREAD_RUNNING;
            current->slice = SLICE_TICKS;
            return;
        }
    }

    ready_head = next->next ? next->next : next;  /* 轮转起点前移，避免饿死 */
    if (current->state == THREAD_RUNNING) current->state = THREAD_READY;
    next->state = THREAD_RUNNING;
    next->slice = SLICE_TICKS;
    sched_switch(current, next);
}

/* 时钟片递减；时间片用完触发重调度 */
void scheduler_tick(void)
{
    if (!sched_enabled) return;         /* ring3 独占运行期间不轮转 */
    if (!current) return;
    if (current->slice > 0) current->slice--;
    if (current->slice == 0) schedule();
}

static void idle_thread(void)
{
    for (;;) hlt();
}

void sched_init(void)
{
    struct process *kern = proc_create("kernel");
    proc_set_current(kern);
    thread_create(kern, idle_thread, "idle");
    active_cr3 = paging_kernel_pml4();
}

/* Stage1.9：给窗口管理器显示的任务数统计（存活线程） */
u32 sched_thread_count(void)
{
    u32 i, n = 0;
    for (i = 0; i < MAX_THREADS; i++) {
        if (thread_pool[i].name[0] && thread_pool[i].state != THREAD_DEAD) n++;
    }
    return n;
}
