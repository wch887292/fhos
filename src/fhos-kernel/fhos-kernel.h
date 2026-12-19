/*
 * fhos-kernel.h - fhos 内核骨架公共头文件
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本头文件定义 fhos 内核骨架的公共 API、错误码枚举 FhosKernelResult、
 * 进程结构 FhosProcess、内存块结构 FhosMemBlock、系统调用表项结构
 * FhosSyscallEntry 与内核实例结构 FhosKernel，并声明内核初始化、
 * 进程创建/查找/终止、调度、内存分配/释放、系统调用注册/分发
 * 与错误码字符串转换等核心函数。
 *
 * 骨架级说明：本组件为纯 C99 实现，仅依赖 C 标准库，不依赖 Linux
 * 内核头文件、不依赖 pthread、不依赖任何第三方库，可在 Windows
 * MinGW gcc 下以 -std=c99 -Wall -Wextra 零告警编译。这是用户态的
 * 内核模型骨架，并非真正可引导的操作系统内核。
 */

#ifndef FHOS_KERNEL_H
#define FHOS_KERNEL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-kernel 版本号 */
#define FHOS_KERNEL_VERSION "0.1.0"

/*
 * 内核内部容量上限，对应 FhosKernel 各数组的固定大小。
 * 进程表、内存表与系统调用表均采用静态数组承载，不做动态扩容。
 */
#define FHOS_PROC_MAX   64    /* 进程表最大槽位数 */
#define FHOS_MEM_MAX   128    /* 内存表最大槽位数 */
#define FHOS_SYSCALL_MAX 32  /* 系统调用表最大条目数 */

/*
 * FhosKernelResult - fhos 内核骨架统一错误码
 *
 * 所有公共函数均返回 FhosKernelResult，FHOS_KERNEL_OK 表示成功，
 * 其余值表示各类错误，便于上层区分失败原因。风格对齐同仓库
 * desktop/fhos-desktop.h 的 FhosDesktopResult 枚举。
 */
typedef enum FhosKernelResult {
    FHOS_KERNEL_OK = 0,            /* 成功 */
    FHOS_KERNEL_ERR_INVALID_ARG,   /* 参数非法（空指针、空名、size 为 0 等） */
    FHOS_KERNEL_ERR_NO_MEMORY,     /* 内存分配失败 */
    FHOS_KERNEL_ERR_LIMIT,         /* 资源数量已达容量上限 */
    FHOS_KERNEL_ERR_NOT_FOUND,     /* 目标条目不存在 */
    FHOS_KERNEL_ERR_ALREADY_EXISTS, /* 系统调用号已被注册 */
    FHOS_KERNEL_ERR_INTERNAL       /* 内部未知错误 */
} FhosKernelResult;

/*
 * FhosProcessState - 进程状态
 */
typedef enum FhosProcessState {
    FHOS_PROC_READY,       /* 就绪，等待调度 */
    FHOS_PROC_RUNNING,     /* 正在运行 */
    FHOS_PROC_BLOCKED,     /* 被阻塞，不参与本轮调度 */
    FHOS_PROC_TERMINATED   /* 已终止，槽位保留不收缩 */
} FhosProcessState;

/*
 * FhosProcess - 进程描述
 *
 * pid     : 进程唯一标识，由内核自增生成，从 1 开始递增
 * name    : 进程名（UTF-8 字符串，以 NUL 结尾，最长 63 字符）
 * priority: 调度优先级，数值越大越优先被选中
 * state   : 当前进程状态
 */
typedef struct FhosProcess {
    int pid;
    char name[64];
    int priority;
    FhosProcessState state;
} FhosProcess;

/*
 * FhosMemBlock - 内存块描述
 *
 * base : 内存块起始地址（由内核自增分配，从 0x10000000 起）
 * size : 内存块大小（字节）
 * used : 是否已使用（1 = 已占用，0 = 空闲可复用）
 */
typedef struct FhosMemBlock {
    unsigned long base;
    size_t size;
    int used;
} FhosMemBlock;

/*
 * FhosSyscallEntry - 系统调用表条目
 *
 * num     : 系统调用号，全局唯一
 * name    : 系统调用名（UTF-8 字符串，以 NUL 结尾，最长 63 字符）
 * handler : 处理函数，接收一个 long 参数，返回 int 结果
 */
typedef struct FhosSyscallEntry {
    int num;
    char name[64];
    int (*handler)(long arg);
} FhosSyscallEntry;

/*
 * FhosKernel - 内核骨架实例
 *
 * procs        : 进程表，静态数组，容量 FHOS_PROC_MAX
 * proc_count   : 当前进程数（含已终止但槽位保留的进程）
 * mem          : 内存表，静态数组，容量 FHOS_MEM_MAX
 * mem_count    : 当前内存块数
 * syscalls     : 系统调用表，静态数组，容量 FHOS_SYSCALL_MAX
 * syscall_count: 当前已注册系统调用数
 * next_pid     : 下一个待分配的 pid（从 1 开始）
 * next_mem_base: 下一个待分配的内存块基址（从 0x10000000 起）
 * sched_cursor : 调度扫描游标，指向下次调度的起始槽位
 */
typedef struct FhosKernel {
    FhosProcess procs[FHOS_PROC_MAX];
    size_t proc_count;
    FhosMemBlock mem[FHOS_MEM_MAX];
    size_t mem_count;
    FhosSyscallEntry syscalls[FHOS_SYSCALL_MAX];
    size_t syscall_count;
    int next_pid;
    unsigned long next_mem_base;
    int sched_cursor;
} FhosKernel;

/*
 * fhos_kernel_init - 初始化内核骨架实例
 *
 * 将整个 FhosKernel 结构体清零，next_pid 设为 1，
 * next_mem_base 设为 0x10000000UL，sched_cursor 设为 0。
 * k 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG，否则返回 FHOS_KERNEL_OK。
 */
FhosKernelResult fhos_kernel_init(FhosKernel *k);

/*
 * fhos_process_create - 创建一个新进程
 *
 * 在进程表中追加一个新进程，pid 取 next_pid 并自增，
 * 将 name 复制到 procs[i].name，priority 原样保存，
 * state 设为 FHOS_PROC_READY。
 *
 * 成功时通过 out_pid 返回新进程的 pid（out_pid 可为 NULL）。
 * proc_count 已达 FHOS_PROC_MAX 时返回 FHOS_KERNEL_ERR_LIMIT；
 * k 或 name 为 NULL、name 为空字符串时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_process_create(FhosKernel *k, const char *name,
                                    int priority, int *out_pid);

/*
 * fhos_process_get - 按 pid 查找进程
 *
 * 在进程表中线性查找 pid 匹配且未被移除的进程，
 * 通过 out_proc 返回其指针（指向 k->procs 内部，out_proc 可为 NULL）。
 * 找到返回 FHOS_KERNEL_OK，未找到返回 FHOS_KERNEL_ERR_NOT_FOUND，
 * k 或 out_proc 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_process_get(FhosKernel *k, int pid, FhosProcess **out_proc);

/*
 * fhos_process_terminate - 按 pid 终止进程
 *
 * 在进程表中查找 pid 匹配的进程，将其 state 置为
 * FHOS_PROC_TERMINATED，槽位保留不收缩数组。
 * 找到并终止返回 FHOS_KERNEL_OK，未找到返回 FHOS_KERNEL_ERR_NOT_FOUND，
 * k 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_process_terminate(FhosKernel *k, int pid);

/*
 * fhos_sched_next - 调度下一个就绪进程
 *
 * 从 sched_cursor 起环形扫描 proc_count 个槽位，跳过 TERMINATED 与
 * BLOCKED 状态，挑选 priority 数值最大的 READY 进程；调度前先把
 * 上一个 RUNNING 进程复位为 READY，再把选中进程的 state 置为 RUNNING，
 * sched_cursor 更新到该槽位后一位，通过 out_pid 返回其 pid。
 *
 * 无候选进程时返回 FHOS_KERNEL_ERR_NOT_FOUND。
 * k 或 out_pid 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_sched_next(FhosKernel *k, int *out_pid);

/*
 * fhos_mem_alloc - 分配一块内存
 *
 * 首次适配：先遍历 mem[] 查找 used 为 0 且 size 大于等于请求 size 的
 * 空闲槽位，找到则标记 used 为 1 并通过 out_block 返回（out_block 可为 NULL）；
 * 没找到空闲槽时，若 mem_count 小于 FHOS_MEM_MAX 则新分配一槽，
 * base 取 next_mem_base、size 取请求 size，next_mem_base 增加
 * size + 0x1000UL；mem_count 已满返回 FHOS_KERNEL_ERR_LIMIT。
 *
 * size 为 0 或 k 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_mem_alloc(FhosKernel *k, size_t size,
                               FhosMemBlock **out_block);

/*
 * fhos_mem_free - 按基址释放一块内存
 *
 * 在 mem[] 中按 base 查找槽位，将其 used 标记为 0（不做相邻块合并，
 * 保持实现简单）。找到返回 FHOS_KERNEL_OK，未找到返回
 * FHOS_KERNEL_ERR_NOT_FOUND，k 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_mem_free(FhosKernel *k, unsigned long base);

/*
 * fhos_syscall_register - 注册一个系统调用
 *
 * 在系统调用表中追加一个条目，num 必须唯一，重复注册返回
 * FHOS_KERNEL_ERR_ALREADY_EXISTS；syscall_count 已达 FHOS_SYSCALL_MAX
 * 时返回 FHOS_KERNEL_ERR_LIMIT；name 或 handler 为 NULL 时返回
 * FHOS_KERNEL_ERR_INVALID_ARG。成功返回 FHOS_KERNEL_OK。
 */
FhosKernelResult fhos_syscall_register(FhosKernel *k, int num,
                                      const char *name,
                                      int (*handler)(long arg));

/*
 * fhos_syscall_dispatch - 分发一个系统调用
 *
 * 按 num 在系统调用表中查找条目并调用其 handler(arg)，
 * 将 handler 返回值写入 out_result（out_result 可为 NULL，此时忽略结果）。
 * 找到并执行返回 FHOS_KERNEL_OK，未找到返回 FHOS_KERNEL_ERR_NOT_FOUND，
 * k 为 NULL 时返回 FHOS_KERNEL_ERR_INVALID_ARG。
 */
FhosKernelResult fhos_syscall_dispatch(FhosKernel *k, int num,
                                      long arg, int *out_result);

/*
 * fhos_kernel_result_str - 将错误码转换为可读字符串
 *
 * 返回与 r 对应的描述字符串，便于上层日志输出。
 */
const char *fhos_kernel_result_str(FhosKernelResult r);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_KERNEL_H */
