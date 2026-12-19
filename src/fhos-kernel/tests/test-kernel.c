/*
 * test-kernel.c - fhos 内核骨架单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 使用标准 assert 覆盖内核骨架的核心行为：
 *   1.  init 后 next_pid 为 1、各 count 为 0
 *   2.  创建 3 个进程 pid 依次为 1, 2, 3
 *   3.  priority 高的进程被 fhos_sched_next 优先选中
 *   4.  调度两次后上一个 RUNNING 进程被复位为 READY
 *   5.  terminate 后该进程不再被调度
 *   6.  process_get 找不到返回 NOT_FOUND
 *   7.  mem_alloc 复用已 free 的槽位（base 不变）
 *   8.  mem_alloc 新槽 base 递增
 *   9.  syscall_register + dispatch 正确调用 handler 并回传结果
 *   10. dispatch 未注册 num 返回 NOT_FOUND
 *   11. 容量上限与 NULL 参数错误路径
 *
 * 目标平台：Windows MinGW gcc / Debian 12，C99，仅标准库。
 * 全部通过打印 PASS 并返回 0，任一断言失败返回 1。
 */

#include "fhos-kernel.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* 系统调用测试用 handler：把参数加倍后返回 */
static int handler_double(long arg)
{
    return (int)(arg * 2);
}

/* 系统调用测试用 handler：固定返回 42，用于验证 out_result 可为 NULL */
static int handler_fixed(long arg)
{
    (void)arg;
    return 42;
}

/*
 * 1. init 后 next_pid 为 1、各 count 为 0
 */
static void test_init(void)
{
    FhosKernel k;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(k.next_pid == 1);
    assert(k.proc_count == 0);
    assert(k.mem_count == 0);
    assert(k.syscall_count == 0);
    assert(k.sched_cursor == 0);
    assert(k.next_mem_base == 0x10000000UL);

    /* NULL 参数错误路径 */
    assert(fhos_kernel_init(NULL) == FHOS_KERNEL_ERR_INVALID_ARG);
}

/*
 * 2. 创建 3 个进程 pid 依次为 1, 2, 3
 */
static void test_process_create(void)
{
    FhosKernel k;
    FhosProcess *proc = NULL;
    int pid = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);

    assert(fhos_process_create(&k, "shell", 10, &pid) == FHOS_KERNEL_OK);
    assert(pid == 1);
    assert(fhos_process_create(&k, "daemon", 5, &pid) == FHOS_KERNEL_OK);
    assert(pid == 2);
    assert(fhos_process_create(&k, "worker", 8, &pid) == FHOS_KERNEL_OK);
    assert(pid == 3);
    assert(k.proc_count == 3);
    assert(k.next_pid == 4);

    /* 名称与优先级被正确保存，初始状态为 READY */
    assert(fhos_process_get(&k, 2, &proc) == FHOS_KERNEL_OK);
    assert(proc != NULL);
    assert(strcmp(proc->name, "daemon") == 0);
    assert(proc->priority == 5);
    assert(proc->state == FHOS_PROC_READY);

    /* name 为 NULL / 空串的非法路径 */
    assert(fhos_process_create(&k, NULL, 1, &pid) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_process_create(&k, "", 1, &pid) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_process_create(NULL, "x", 1, &pid) == FHOS_KERNEL_ERR_INVALID_ARG);
}

/*
 * 3. priority 高的进程被 fhos_sched_next 优先选中
 */
static void test_sched_priority(void)
{
    FhosKernel k;
    FhosProcess *proc = NULL;
    int pid = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "low", 1, NULL) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "high", 9, NULL) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "mid", 5, NULL) == FHOS_KERNEL_OK);

    assert(fhos_sched_next(&k, &pid) == FHOS_KERNEL_OK);
    assert(pid == 2); /* high 的优先级最高，应被选中 */

    assert(fhos_process_get(&k, 2, &proc) == FHOS_KERNEL_OK);
    assert(proc->state == FHOS_PROC_RUNNING);
}

/*
 * 4. 调度两次后上一个 RUNNING 进程被复位为 READY
 *
 * 第一次调度选中 high（pid 2）置为 RUNNING；第二次调度时内部先把
 * RUNNING 复位为 READY，high 重新参与竞争并再次胜出。若没有复位逻辑，
 * 第二次调度会跳过 RUNNING 的 high 而选中次高的 mid。
 */
static void test_sched_reset_running(void)
{
    FhosKernel k;
    FhosProcess *proc = NULL;
    int pid = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "low", 1, NULL) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "high", 9, NULL) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "mid", 5, NULL) == FHOS_KERNEL_OK);

    assert(fhos_sched_next(&k, &pid) == FHOS_KERNEL_OK);
    assert(pid == 2);

    /* 第二次调度：high 必须先复位为 READY 才能再次被选中 */
    assert(fhos_sched_next(&k, &pid) == FHOS_KERNEL_OK);
    assert(pid == 2);
    assert(fhos_process_get(&k, 2, &proc) == FHOS_KERNEL_OK);
    assert(proc->state == FHOS_PROC_RUNNING);
}

/*
 * 5. terminate 后该进程不再被调度
 */
static void test_terminate(void)
{
    FhosKernel k;
    FhosProcess *proc = NULL;
    int pid = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "only", 3, NULL) == FHOS_KERNEL_OK);

    assert(fhos_process_terminate(&k, 1) == FHOS_KERNEL_OK);
    assert(fhos_process_get(&k, 1, &proc) == FHOS_KERNEL_OK);
    assert(proc->state == FHOS_PROC_TERMINATED);

    /* 唯一进程已终止，调度应无候选 */
    assert(fhos_sched_next(&k, &pid) == FHOS_KERNEL_ERR_NOT_FOUND);

    /* terminate 不存在的 pid 返回 NOT_FOUND */
    assert(fhos_process_terminate(&k, 99) == FHOS_KERNEL_ERR_NOT_FOUND);
}

/*
 * 6. process_get 找不到返回 NOT_FOUND
 */
static void test_process_get_not_found(void)
{
    FhosKernel k;
    FhosProcess *proc = NULL;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_process_create(&k, "alpha", 2, NULL) == FHOS_KERNEL_OK);

    assert(fhos_process_get(&k, 99, &proc) == FHOS_KERNEL_ERR_NOT_FOUND);
    assert(fhos_process_get(&k, 1, NULL) == FHOS_KERNEL_ERR_INVALID_ARG);
}

/*
 * 7. mem_alloc 复用已 free 的槽位（base 不变）
 */
static void test_mem_reuse(void)
{
    FhosKernel k;
    FhosMemBlock *block = NULL;
    unsigned long first_base;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);

    assert(fhos_mem_alloc(&k, 0x100, &block) == FHOS_KERNEL_OK);
    assert(block != NULL);
    first_base = block->base;
    assert(block->used == 1);

    assert(fhos_mem_free(&k, first_base) == FHOS_KERNEL_OK);

    /* 释放后同一请求应命中原槽位，base 不变 */
    assert(fhos_mem_alloc(&k, 0x100, &block) == FHOS_KERNEL_OK);
    assert(block != NULL);
    assert(block->base == first_base);
    assert(block->used == 1);
    assert(k.mem_count == 1); /* 复用而非新增槽位 */

    /* 释放不存在的 base 返回 NOT_FOUND */
    assert(fhos_mem_free(&k, 0x99999999UL) == FHOS_KERNEL_ERR_NOT_FOUND);
}

/*
 * 8. mem_alloc 新槽 base 递增
 */
static void test_mem_alloc_increment(void)
{
    FhosKernel k;
    FhosMemBlock *block = NULL;
    unsigned long base1;
    unsigned long base2;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);

    assert(fhos_mem_alloc(&k, 0x2000, &block) == FHOS_KERNEL_OK);
    base1 = block->base;

    /* 第一块未释放，新请求只能追加新槽：base = base1 + size + 0x1000 */
    assert(fhos_mem_alloc(&k, 0x1000, &block) == FHOS_KERNEL_OK);
    base2 = block->base;
    assert(base2 == base1 + 0x2000UL + 0x1000UL);
    assert(k.mem_count == 2);

    /* size 为 0 的非法路径 */
    assert(fhos_mem_alloc(&k, 0, &block) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_mem_alloc(NULL, 0x100, &block) == FHOS_KERNEL_ERR_INVALID_ARG);
}

/*
 * 9. syscall_register + dispatch 正确调用 handler 并回传结果
 */
static void test_syscall_dispatch(void)
{
    FhosKernel k;
    int result = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_syscall_register(&k, 1, "double", handler_double) == FHOS_KERNEL_OK);
    assert(fhos_syscall_register(&k, 2, "fixed", handler_fixed) == FHOS_KERNEL_OK);
    assert(k.syscall_count == 2);

    assert(fhos_syscall_dispatch(&k, 1, 21, &result) == FHOS_KERNEL_OK);
    assert(result == 42);

    assert(fhos_syscall_dispatch(&k, 2, 0, &result) == FHOS_KERNEL_OK);
    assert(result == 42);

    /* out_result 可为 NULL，此时仍应执行 handler */
    assert(fhos_syscall_dispatch(&k, 1, 5, NULL) == FHOS_KERNEL_OK);
}

/*
 * 10. dispatch 未注册 num 返回 NOT_FOUND
 */
static void test_syscall_not_found(void)
{
    FhosKernel k;
    int result = 0;

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_syscall_register(&k, 7, "echo", handler_fixed) == FHOS_KERNEL_OK);

    assert(fhos_syscall_dispatch(&k, 99, 1, &result) == FHOS_KERNEL_ERR_NOT_FOUND);
}

/*
 * 11. 容量上限与 NULL 参数错误路径
 */
static void test_capacity_and_null(void)
{
    FhosKernel k;
    FhosMemBlock *block = NULL;
    int pid = 0;
    size_t i;

    /* 进程表容量上限 */
    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    for (i = 0; i < FHOS_PROC_MAX; ++i) {
        assert(fhos_process_create(&k, "p", 1, NULL) == FHOS_KERNEL_OK);
    }
    assert(k.proc_count == FHOS_PROC_MAX);
    assert(fhos_process_create(&k, "overflow", 1, &pid) == FHOS_KERNEL_ERR_LIMIT);

    /* 内存表容量上限 */
    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    for (i = 0; i < FHOS_MEM_MAX; ++i) {
        assert(fhos_mem_alloc(&k, 0x100, &block) == FHOS_KERNEL_OK);
    }
    assert(k.mem_count == FHOS_MEM_MAX);
    assert(fhos_mem_alloc(&k, 0x100, &block) == FHOS_KERNEL_ERR_LIMIT);

    /* 系统调用表容量上限与重复注册 */
    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    for (i = 0; i < FHOS_SYSCALL_MAX; ++i) {
        assert(fhos_syscall_register(&k, (int)i + 1, "s", handler_fixed) == FHOS_KERNEL_OK);
    }
    assert(fhos_syscall_register(&k, FHOS_SYSCALL_MAX + 1, "s", handler_fixed)
           == FHOS_KERNEL_ERR_LIMIT);

    assert(fhos_kernel_init(&k) == FHOS_KERNEL_OK);
    assert(fhos_syscall_register(&k, 100, "dup", handler_fixed) == FHOS_KERNEL_OK);
    assert(fhos_syscall_register(&k, 100, "dup", handler_fixed)
           == FHOS_KERNEL_ERR_ALREADY_EXISTS);

    /* 各函数 NULL 参数错误路径 */
    assert(fhos_process_terminate(NULL, 1) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_sched_next(NULL, &pid) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_mem_free(NULL, 0x10000000UL) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_syscall_dispatch(NULL, 1, 0, &pid) == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_syscall_register(&k, 200, NULL, handler_fixed)
           == FHOS_KERNEL_ERR_INVALID_ARG);
    assert(fhos_syscall_register(&k, 200, "noh", NULL)
           == FHOS_KERNEL_ERR_INVALID_ARG);

    /* 空进程表调度返回 NOT_FOUND */
    assert(fhos_sched_next(&k, &pid) == FHOS_KERNEL_ERR_NOT_FOUND);

    /* 错误码字符串转换不崩溃 */
    assert(fhos_kernel_result_str(FHOS_KERNEL_OK) != NULL);
    assert(fhos_kernel_result_str(FHOS_KERNEL_ERR_LIMIT) != NULL);
}

int main(void)
{
    test_init();
    test_process_create();
    test_sched_priority();
    test_sched_reset_running();
    test_terminate();
    test_process_get_not_found();
    test_mem_reuse();
    test_mem_alloc_increment();
    test_syscall_dispatch();
    test_syscall_not_found();
    test_capacity_and_null();

    printf("PASS\n");
    return 0;
}
