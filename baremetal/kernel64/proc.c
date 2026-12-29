/* ============================================================
 * 进程对象（PCB）
 * - 静态进程池，独立地址空间页表根
 * - 线程挂入进程链表，句柄表按进程隔离
 * ============================================================ */

#include "proc.h"
#include "thread.h"

extern u64 paging_kernel_pml4(void);

static struct process proc_pool[MAX_PROCESSES];
static u32 next_pid = 1;
static struct process *current_proc = NULL;

struct process *proc_create(const char *name)
{
    int i;
    struct process *p = NULL;

    for (i = 0; i < MAX_PROCESSES; i++) {
        if (!proc_pool[i].used) { p = &proc_pool[i]; break; }
    }
    if (!p) return NULL;

    /* Stage1.6：每个进程拿一套自己的地址空间（内核低半区共享、
     * 用户槽私有），不再是"复制内核 PML4 然后往里塞用户页"。 */
    p->pid = next_pid++;
    p->pml4 = paging_create_user_space();
    if (!p->pml4) return NULL;
    p->threads = NULL;
    p->thread_count = 0;
    p->teb = 0;
    memset(p->handles, 0, sizeof(p->handles));

    memset(p->name, 0, sizeof(p->name));
    if (name) {
        u64 n = strlen(name);
        if (n >= PROC_NAME_MAX) n = PROC_NAME_MAX - 1;
        memcpy(p->name, name, n);
    }

    p->used = 1;
    return p;
}

void proc_destroy(struct process *p)
{
    if (!p || !p->used) return;
    if (p->pml4) paging_destroy_user_space(p->pml4);
    memset(p, 0, sizeof(*p));
}

/* 只摘掉 PCB 记录，页表由调用方自己回收（usermode 需要先切回内核 CR3） */
void proc_release(struct process *p)
{
    if (!p) return;
    memset(p, 0, sizeof(*p));
}

struct process *proc_current(void)
{
    return current_proc;
}

void proc_set_current(struct process *p)
{
    current_proc = p;
}

int proc_add_thread(struct process *p, struct thread *t)
{
    if (!p || !t) return -1;
    t->proc = p;
    t->next = p->threads;
    p->threads = t;
    p->thread_count++;
    return 0;
}

u32 proc_alloc_handle(struct process *p, u32 type, u32 data)
{
    int i;
    if (!p) return 0;
    for (i = 0; i < MAX_HANDLES; i++) {
        if (!p->handles[i].used) {
            p->handles[i].used = 1;
            p->handles[i].type = type;
            p->handles[i].data = data;
            return (u32)(i + 1);        /* 句柄从 1 起，0 表示无效 */
        }
    }
    return 0;
}

void proc_free_handle(struct process *p, u32 h)
{
    if (!p || h == 0 || h > MAX_HANDLES) return;
    p->handles[h - 1].used = 0;
    p->handles[h - 1].type = HANDLE_NONE;
    p->handles[h - 1].data = 0;
}
