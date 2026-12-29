#ifndef FHOS_PROC_H
#define FHOS_PROC_H

#include "kernel.h"

#define PROC_NAME_MAX 16
#define MAX_PROCESSES 8
#define MAX_HANDLES   16

enum handle_type {
    HANDLE_NONE = 0,
    HANDLE_FILE
};

struct handle {
    int  used;
    u32  type;
    u32  data;                 /* 关联对象（fd / vnode 索引等） */
};

struct process {
    u32  pid;
    char name[PROC_NAME_MAX];
    u64 *pml4;                 /* 独立地址空间页表根（CR3） */
    struct thread *threads;
    u32  thread_count;
    struct handle handles[MAX_HANDLES];
    u64  teb;                  /* Stage1.8.4：用户态 TEB 虚拟地址，0 = 无（纯 syscall 进程） */
    int  used;
};

struct process *proc_create(const char *name);
void  proc_destroy(struct process *p);      /* 释放 PCB 记录与页表 */
void  proc_release(struct process *p);      /* 只释放 PCB 记录，页表由调用方回收 */
struct process *proc_current(void);
void  proc_set_current(struct process *p);
int   proc_add_thread(struct process *p, struct thread *t);
u32   proc_alloc_handle(struct process *p, u32 type, u32 data);
void  proc_free_handle(struct process *p, u32 h);

#endif
