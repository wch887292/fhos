# fhos-kernel

fhos-kernel 是飞虹系统（fhos）的内核骨架组件，以纯 C99 在用户态模拟
操作系统内核的核心机制：进程表管理、基于优先级的调度、内存块分配
（首次适配算法）与系统调用表注册/分发。

署名：
- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

- `fhos-kernel.h`：公共头文件，定义错误码枚举 `FhosKernelResult`、
  进程结构 `FhosProcess`、内存块结构 `FhosMemBlock`、系统调用表项
  结构 `FhosSyscallEntry`、内核实例结构 `FhosKernel` 以及容量宏
  `FHOS_PROC_MAX`、`FHOS_MEM_MAX`、`FHOS_SYSCALL_MAX`，并声明全部
  公共 API。
- `fhos-kernel.c`：内核骨架实现，包含进程创建/查找/终止、调度、
  内存分配/释放、系统调用注册/分发与错误码字符串转换。
- `tests/test-kernel.c`：单元测试，覆盖初始化、进程、调度、内存、
  系统调用与容量/非法参数等 11 组场景。

## 与 Linux 内核的关系

本组件是**用户态的内核模型骨架**，不是真正可引导的操作系统内核。
它不运行在内核态，不接管物理内存，不做中断处理，也不直接操作硬件；
只是把内核里最经典的几类管理机制（进程表、调度器、内存分配器、
系统调用表）抽象成可在普通 C 程序里直接编译运行的数据结构与函数，
用于验证飞虹系统的分层设计思路。接口风格与同仓库 `desktop/` 组件
保持一致，后续若接入真正的内核态实现，公共 API 可作为对齐基准。

## API 一览

所有公共 API 均以 `fhos_` 前缀命名，返回 `FhosKernelResult` 错误码：

- `FhosKernelResult fhos_kernel_init(FhosKernel *k)`：初始化内核实例，
  清零结构体，`next_pid` 从 1 起、`next_mem_base` 从 0x10000000 起、
  `sched_cursor` 从 0 起。
- `FhosKernelResult fhos_process_create(FhosKernel *k, const char *name, int priority, int *out_pid)`：
  创建进程，分配自增 pid，状态置为 READY。
- `FhosKernelResult fhos_process_get(FhosKernel *k, int pid, FhosProcess **out_proc)`：
  按 pid 查找进程，返回槽位指针。
- `FhosKernelResult fhos_process_terminate(FhosKernel *k, int pid)`：
  终止进程，槽位保留不收缩。
- `FhosKernelResult fhos_sched_next(FhosKernel *k, int *out_pid)`：
  调度下一个就绪进程，返回选中的 pid。
- `FhosKernelResult fhos_mem_alloc(FhosKernel *k, size_t size, FhosMemBlock **out_block)`：
  分配内存块，优先复用空闲槽。
- `FhosKernelResult fhos_mem_free(FhosKernel *k, unsigned long base)`：
  按基址释放内存块。
- `FhosKernelResult fhos_syscall_register(FhosKernel *k, int num, const char *name, int (*handler)(long arg))`：
  注册系统调用，调用号必须唯一。
- `FhosKernelResult fhos_syscall_dispatch(FhosKernel *k, int num, long arg, int *out_result)`：
  分发系统调用，调用对应 handler 并回传结果。
- `const char *fhos_kernel_result_str(FhosKernelResult r)`：
  错误码转可读字符串。

### 错误码

`FhosKernelResult` 枚举从 `FHOS_KERNEL_OK = 0` 起始：

- `FHOS_KERNEL_OK`：成功。
- `FHOS_KERNEL_ERR_INVALID_ARG`：参数非法（空指针、空名、size 为 0 等）。
- `FHOS_KERNEL_ERR_NO_MEMORY`：内存分配失败（骨架中预留，当前实现未用到）。
- `FHOS_KERNEL_ERR_LIMIT`：资源数量已达容量上限。
- `FHOS_KERNEL_ERR_NOT_FOUND`：目标条目不存在。
- `FHOS_KERNEL_ERR_ALREADY_EXISTS`：系统调用号已被注册。规格允许在
  「LIMIT 类错误」与「专门的 ALREADY_EXISTS 错误」中二选一，本组件
  选择专门的 `FHOS_KERNEL_ERR_ALREADY_EXISTS`，语义更精确。
- `FHOS_KERNEL_ERR_INTERNAL`：内部未知错误。

## 调度算法

调度采用**基于优先级的环形扫描**：

1. 调度开始时，先把当前处于 `FHOS_PROC_RUNNING` 的进程复位为
   `FHOS_PROC_READY`，使其重新参与本轮竞争；
2. 从 `sched_cursor` 起，按环形顺序扫描 `proc_count` 个槽位，跳过
   `FHOS_PROC_TERMINATED` 与 `FHOS_PROC_BLOCKED` 状态；
3. 在剩余的 READY 进程中挑选 `priority` 数值最大的一个，将其状态
   置为 `FHOS_PROC_RUNNING`；
4. `sched_cursor` 更新到选中槽位的后一位，保证下次调度从新的起点
   开始扫描，避免长期饿死尾部进程；
5. 通过 `out_pid` 返回选中的 pid；若无任何 READY 候选，返回
   `FHOS_KERNEL_ERR_NOT_FOUND`。

## 内存算法

内存分配采用**首次适配（first-fit）**：

1. 遍历 `mem[]` 已有槽位，寻找 `used` 为 0 且 `size` 大于等于请求
   `size` 的空闲块，命中后标记 `used` 为 1 并返回，实现槽位复用；
2. 若没有满足条件的空闲块，且 `mem_count` 未达 `FHOS_MEM_MAX`，
   则在表尾追加新块：`base` 取 `next_mem_base`，`size` 取请求大小，
   然后 `next_mem_base` 增加 `size + 0x1000UL`，块间预留固定间隔，
   模拟页对齐的分配行为；
3. `mem_count` 已满则返回 `FHOS_KERNEL_ERR_LIMIT`；
4. 释放只按 `base` 找到槽位并置 `used` 为 0，**不做相邻块合并**，
   保持实现简单。

## 文件结构

```
src/fhos-kernel/
  - fhos-kernel.h        公共头文件：类型定义与 API 声明
  - fhos-kernel.c        内核骨架实现
  - tests/test-kernel.c  单元测试（11 组场景）
  - Makefile             构建脚本（all / test / clean）
  - README.md            本说明文档
```

## 测试用例清单

`tests/test-kernel.c` 覆盖以下场景：

1. init 后 `next_pid` 为 1、各 count 为 0；
2. 创建 3 个进程 pid 依次为 1、2、3，名称与优先级正确保存；
3. priority 高的进程被 `fhos_sched_next` 优先选中；
4. 调度两次后上一个 RUNNING 进程被复位为 READY 并可再次被选中；
5. terminate 后该进程不再被调度，且终止不存在 pid 返回 NOT_FOUND；
6. process_get 找不到 pid 返回 NOT_FOUND；
7. mem_alloc 复用已 free 的槽位，base 不变、槽数不增；
8. mem_alloc 无空闲槽时新槽 base 按 `size + 0x1000` 递增；
9. syscall_register 加 dispatch 正确调用 handler 并回传结果，
   且 out_result 可为 NULL；
10. dispatch 未注册 num 返回 NOT_FOUND；
11. 进程表/内存表/系统调用表容量上限，重复注册系统调用，
    以及各函数 NULL 参数的错误路径。

## 编译运行

环境要求：Windows MinGW gcc 或 Debian 12 的 gcc，支持 C99，
仅使用 C 标准库，不依赖第三方库。

```sh
# 编译并运行单元测试（在 src/fhos-kernel 目录下）
make test

# 只编译测试程序
make all

# 清理构建产物
make clean
```

`make test` 编译时使用 `-std=c99 -Wall -Wextra`，要求零告警；
测试全部通过时打印 `PASS` 且退出码为 0，任一断言失败则返回 1。

也可以在仓库根目录执行 `bash scripts/run-tests.sh`，一次性运行
全部模块（含 fhos-kernel）的单元测试。
