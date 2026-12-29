#ifndef FHOS_UMSCHED_H
#define FHOS_UMSCHED_H

#include "kernel.h"

/* ============================================================
 * 多进程并发调度（Stage1.7）
 *
 * 与 Stage1.6 的 usermode_start() 的区别：
 *   - 用户进程不再"独占 CPU 直到死掉"，而是做成普通线程进就绪队列，
 *     和内核线程一起被轮转；
 *   - 每次 switch_to 前按目标线程所属进程写 CR3（内核低半区共享、
 *     用户槽私有），因此并发进程各自活在自己的地址空间里；
 *   - TSS.RSP0 / SYSCALL 内核栈随线程切换（ring3 -> ring0 落到
 *     该线程自己的内核栈上）。
 *
 * 用法：umsched_demo() 阻塞调用，直到所有用户进程退出后返回。
 * ============================================================ */

/* 启动 4 个用户进程（3 个正常循环退出 + 1 个越权探针被隔离击杀），
 * 并发运行到全部结束，回收耗时统计与全部资源。成功返回 0。 */
int umsched_demo(void);

/* Stage1.8.2 演示：跑用户态堆压力程序（逐页缺页补页），阻塞到结束。 */
int umsched_heap_demo(void);

/* 从 FAT32 卷里读一个 PE32+ 映像装载并以 ring3 执行（阻塞到结束）。 */
int umsched_run_pe(const char *file);

/* 当前是否有用户进程在跑 */
int umsched_alive(void);

/* 被 thread_exit / 用户态异常路径调用：登记死亡、唤醒等待者 */
void umsched_thread_died(void);

#endif
