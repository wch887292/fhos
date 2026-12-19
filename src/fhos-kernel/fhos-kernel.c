/*
 * fhos-kernel.c - fhos 内核骨架实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本文件实现 fhos-kernel.h 声明的内核骨架：进程表管理（创建/查找/终止）、
 * 基于优先级的环形调度、首次适配内存分配与系统调用表注册/分发。
 * 全部逻辑仅使用 C 标准库，纯 C99，无 Linux 内核依赖、无 pthread、
 * 无第三方库，可在 Windows MinGW gcc 下以 -std=c99 -Wall -Wextra
 * 零告警编译。这是用户态的内核模型骨架，不是真正可引导的内核。
 */

#include "fhos-kernel.h"

#include <string.h>

/*
 * fhos_kernel_init - 初始化内核骨架实例
 *
 * 清零整个结构体，再按规格写入初始游标：next_pid 从 1 起、
 * next_mem_base 从 0x10000000UL 起、sched_cursor 从 0 起。
 */
FhosKernelResult fhos_kernel_init(FhosKernel *k)
{
    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    memset(k, 0, sizeof(*k));
    k->next_pid = 1;
    k->next_mem_base = 0x10000000UL;
    k->sched_cursor = 0;

    return FHOS_KERNEL_OK;
}

/*
 * fhos_process_create - 创建一个新进程
 *
 * 在进程表末尾追加槽位，pid 取 next_pid 并自增，name 原样复制，
 * priority 原样保存，state 初始化为 FHOS_PROC_READY。
 */
FhosKernelResult fhos_process_create(FhosKernel *k, const char *name,
                                    int priority, int *out_pid)
{
    size_t idx;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (name == NULL || name[0] == '\0') {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (k->proc_count >= FHOS_PROC_MAX) {
        return FHOS_KERNEL_ERR_LIMIT;
    }

    idx = k->proc_count;
    k->procs[idx].pid = k->next_pid;
    (void)strncpy(k->procs[idx].name, name, sizeof(k->procs[idx].name) - 1);
    k->procs[idx].name[sizeof(k->procs[idx].name) - 1] = '\0';
    k->procs[idx].priority = priority;
    k->procs[idx].state = FHOS_PROC_READY;

    k->proc_count++;
    k->next_pid++;

    if (out_pid != NULL) {
        *out_pid = k->procs[idx].pid;
    }

    return FHOS_KERNEL_OK;
}

/*
 * fhos_process_get - 按 pid 查找进程
 *
 * 线性遍历进程表，命中 pid 即通过 out_proc 返回槽位指针。
 * 终止的进程槽位保留，仍可被查找到。
 */
FhosKernelResult fhos_process_get(FhosKernel *k, int pid, FhosProcess **out_proc)
{
    size_t i;

    if (k == NULL || out_proc == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    for (i = 0; i < k->proc_count; ++i) {
        if (k->procs[i].pid == pid) {
            *out_proc = &k->procs[i];
            return FHOS_KERNEL_OK;
        }
    }

    return FHOS_KERNEL_ERR_NOT_FOUND;
}

/*
 * fhos_process_terminate - 按 pid 终止进程
 *
 * 命中后仅把 state 置为 FHOS_PROC_TERMINATED，槽位保留不收缩，
 * 进程记录与调度游标位置均不受影响。
 */
FhosKernelResult fhos_process_terminate(FhosKernel *k, int pid)
{
    size_t i;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    for (i = 0; i < k->proc_count; ++i) {
        if (k->procs[i].pid == pid) {
            k->procs[i].state = FHOS_PROC_TERMINATED;
            return FHOS_KERNEL_OK;
        }
    }

    return FHOS_KERNEL_ERR_NOT_FOUND;
}

/*
 * fhos_sched_next - 调度下一个就绪进程
 *
 * 先把当前处于 RUNNING 的进程复位为 READY，再从 sched_cursor 起
 * 环形扫描 proc_count 个槽位，跳过 TERMINATED 与 BLOCKED，
 * 挑选 priority 数值最大的 READY 进程，置为 RUNNING 并更新游标。
 */
FhosKernelResult fhos_sched_next(FhosKernel *k, int *out_pid)
{
    size_t i;
    size_t idx;
    int best_idx = -1;
    int best_priority;

    if (k == NULL || out_pid == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (k->proc_count == 0) {
        return FHOS_KERNEL_ERR_NOT_FOUND;
    }

    /* 复位上一个 RUNNING 进程，使其重新参与调度竞争 */
    for (i = 0; i < k->proc_count; ++i) {
        if (k->procs[i].state == FHOS_PROC_RUNNING) {
            k->procs[i].state = FHOS_PROC_READY;
        }
    }

    /* 环形扫描，挑优先级数值最大的 READY 进程 */
    best_priority = 0;
    for (i = 0; i < k->proc_count; ++i) {
        idx = (size_t)((k->sched_cursor + (int)i) % (int)k->proc_count);
        if (k->procs[idx].state != FHOS_PROC_READY) {
            continue;
        }
        if (best_idx < 0 || k->procs[idx].priority > best_priority) {
            best_idx = (int)idx;
            best_priority = k->procs[idx].priority;
        }
    }

    if (best_idx < 0) {
        return FHOS_KERNEL_ERR_NOT_FOUND;
    }

    k->procs[best_idx].state = FHOS_PROC_RUNNING;
    k->sched_cursor = best_idx + 1;
    *out_pid = k->procs[best_idx].pid;

    return FHOS_KERNEL_OK;
}

/*
 * fhos_mem_alloc - 首次适配分配内存
 *
 * 优先复用 used 为 0 且容量足够的空闲槽位；无空闲槽且表未满时
 * 在表尾追加新块，基址自增分配，块间预留 0x1000 字节间隔。
 */
FhosKernelResult fhos_mem_alloc(FhosKernel *k, size_t size,
                               FhosMemBlock **out_block)
{
    size_t i;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (size == 0) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    /* 首次适配：遍历已有槽位，寻找够用的空闲块 */
    for (i = 0; i < k->mem_count; ++i) {
        if (k->mem[i].used == 0 && k->mem[i].size >= size) {
            k->mem[i].used = 1;
            if (out_block != NULL) {
                *out_block = &k->mem[i];
            }
            return FHOS_KERNEL_OK;
        }
    }

    /* 无空闲槽：表已满则报容量错误，否则追加新块 */
    if (k->mem_count >= FHOS_MEM_MAX) {
        return FHOS_KERNEL_ERR_LIMIT;
    }

    i = k->mem_count;
    k->mem[i].base = k->next_mem_base;
    k->mem[i].size = size;
    k->mem[i].used = 1;
    k->mem_count++;
    k->next_mem_base += size + 0x1000UL;

    if (out_block != NULL) {
        *out_block = &k->mem[i];
    }

    return FHOS_KERNEL_OK;
}

/*
 * fhos_mem_free - 按基址释放内存
 *
 * 命中后仅把 used 置为 0，不做相邻块合并，保持实现简单。
 */
FhosKernelResult fhos_mem_free(FhosKernel *k, unsigned long base)
{
    size_t i;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    for (i = 0; i < k->mem_count; ++i) {
        if (k->mem[i].base == base) {
            k->mem[i].used = 0;
            return FHOS_KERNEL_OK;
        }
    }

    return FHOS_KERNEL_ERR_NOT_FOUND;
}

/*
 * fhos_syscall_register - 注册一个系统调用
 *
 * 系统调用号必须全局唯一，重复注册返回 FHOS_KERNEL_ERR_ALREADY_EXISTS。
 */
FhosKernelResult fhos_syscall_register(FhosKernel *k, int num,
                                      const char *name,
                                      int (*handler)(long arg))
{
    size_t i;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (name == NULL || name[0] == '\0' || handler == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }
    if (k->syscall_count >= FHOS_SYSCALL_MAX) {
        return FHOS_KERNEL_ERR_LIMIT;
    }

    /* 校验 num 唯一性 */
    for (i = 0; i < k->syscall_count; ++i) {
        if (k->syscalls[i].num == num) {
            return FHOS_KERNEL_ERR_ALREADY_EXISTS;
        }
    }

    i = k->syscall_count;
    k->syscalls[i].num = num;
    (void)strncpy(k->syscalls[i].name, name, sizeof(k->syscalls[i].name) - 1);
    k->syscalls[i].name[sizeof(k->syscalls[i].name) - 1] = '\0';
    k->syscalls[i].handler = handler;
    k->syscall_count++;

    return FHOS_KERNEL_OK;
}

/*
 * fhos_syscall_dispatch - 分发一个系统调用
 *
 * 按 num 命中条目后调用其 handler，返回值写入 out_result（可为 NULL）。
 */
FhosKernelResult fhos_syscall_dispatch(FhosKernel *k, int num,
                                      long arg, int *out_result)
{
    size_t i;

    if (k == NULL) {
        return FHOS_KERNEL_ERR_INVALID_ARG;
    }

    for (i = 0; i < k->syscall_count; ++i) {
        if (k->syscalls[i].num == num) {
            if (out_result != NULL) {
                *out_result = k->syscalls[i].handler(arg);
            } else {
                (void)k->syscalls[i].handler(arg);
            }
            return FHOS_KERNEL_OK;
        }
    }

    return FHOS_KERNEL_ERR_NOT_FOUND;
}

/*
 * fhos_kernel_result_str - 将错误码转换为可读字符串
 */
const char *fhos_kernel_result_str(FhosKernelResult r)
{
    switch (r) {
    case FHOS_KERNEL_OK:
        return "OK";
    case FHOS_KERNEL_ERR_INVALID_ARG:
        return "invalid argument";
    case FHOS_KERNEL_ERR_NO_MEMORY:
        return "no memory";
    case FHOS_KERNEL_ERR_LIMIT:
        return "resource limit reached";
    case FHOS_KERNEL_ERR_NOT_FOUND:
        return "not found";
    case FHOS_KERNEL_ERR_ALREADY_EXISTS:
        return "already exists";
    case FHOS_KERNEL_ERR_INTERNAL:
        return "internal error";
    default:
        return "unknown";
    }
}
