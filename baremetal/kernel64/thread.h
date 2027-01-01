#ifndef FHOS_THREAD_H
#define FHOS_THREAD_H

#include "kernel.h"

#define THREAD_NAME_MAX 16
#define KERNEL_STACK_PAGES 4
#define KERNEL_STACK_SIZE  (KERNEL_STACK_PAGES * 4096u)

enum thread_state {
    THREAD_READY = 0,
    THREAD_RUNNING,
    THREAD_BLOCKED,
    THREAD_DEAD
};

struct process;

struct thread {
    /* 必须是第一个成员：context.S 的 switch_to 用 (%rdi)/(%rsi) 直接
     * 读写偏移 0 的槽位保存/恢复栈指针。放到后面会让 rsp 恢复成垃圾值，
     * 首次切线程即三重故障。详见文件末尾的静态断言。 */
    u64 *rsp;                  /* 保存的内核栈指针（硬性位于偏移 0） */
    u64  tid;
    enum thread_state state;
    u64  stack_base;
    u64  stack_size;
    u64  kstack_top;           /* 该线程的内核栈顶（TSS.RSP0 / SYSCALL 落地栈） */
    u64  cr3;                  /* 归属进程页表根；0 = 内核地址空间 */
    int  is_user;              /* 1 = ring3 用户线程 */
    char name[THREAD_NAME_MAX];
    struct process *proc;      /* 归属进程 */
    s32  prio;                 /* 优先级（骨架，暂未参与调度） */
    u32  slice;                /* 剩余时间片（时钟 tick 数） */
    struct thread *next;
    struct thread *prev;
    /* 被 switch_to 保存/恢复的通用寄存器（与中断帧一致） */
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rdi, rsi, rbp, rbx, rdx, rcx, rax;
};

/* 内核线程：入口函数在 ring0 跑 */
struct thread *thread_create(struct process *proc, void (*entry)(void),
                             const char *name);

/* ring3 用户线程：初始栈上预置 iretq 帧，switch_to 的 ret 落到
 * user_thread_stub，由它 iretq 进用户态。entry/user_rsp 为虚拟地址。 */
struct thread *thread_create_user(struct process *proc, u64 entry, u64 user_rsp,
                                  const char *name);

/* 把一段已经存在的执行上下文（如 kmain 主流程）纳入调度 */
void sched_adopt(struct thread *t);

/* kmain 主流程的 TCB 由调度器内部持有，避免外部模块自建静态结构被写坏 */
struct thread *sched_register_main(void);
struct thread *sched_main_thread(void);
void sched_resync_main(void);

void schedule(void);
void thread_exit(void) __attribute__((noreturn));

/* Stage1.9：存活线程数，供窗口管理器的状态面板显示 */
u32  sched_thread_count(void);
struct thread *current_thread(void);

/* 硬约束：context.S 假定 rsp 在偏移 0。编译器若改了布局，这里直接报错。 */
_Static_assert(__builtin_offsetof(struct thread, rsp) == 0,
               "switch_to requires struct thread.rsp at offset 0");

#endif
