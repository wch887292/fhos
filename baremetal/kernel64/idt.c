#include "kernel.h"
#include "mouse.h"
#include "syscall.h"
#include "thread.h"
#include "proc.h"

/* 64 位中断门描述符（16 字节） */
struct idt_entry {
    u16 off_lo;
    u16 selector;
    u8  ist;
    u8  flags;
    u16 off_hi;
    u32 off_hh;
    u32 reserved;
} __attribute__((packed));

struct idt_ptr {
    u16 limit;
    u64 base;
} __attribute__((packed));

/* 与 isr64.S 压栈顺序一致 */
struct regs {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rdi, rsi, rbp, rsp, rbx, rdx, rcx, rax;
    u64 int_no, err_code;
    u64 rip, cs, rflags;
};

static struct idt_entry idt[256];
static struct idt_ptr   idp;

extern void isr0(void);  extern void isr1(void);  extern void isr2(void);  extern void isr3(void);
extern void isr4(void);  extern void isr5(void);  extern void isr6(void);  extern void isr7(void);
extern void isr8(void);  extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void); extern void isr15(void);
extern void isr16(void); extern void isr17(void); extern void isr18(void); extern void isr19(void);
extern void isr20(void); extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void); extern void isr27(void);
extern void isr28(void); extern void isr29(void); extern void isr30(void); extern void isr31(void);
extern void irq0(void);  extern void irq1(void);  extern void irq2(void);  extern void irq3(void);
extern void irq4(void);  extern void irq5(void);  extern void irq6(void);  extern void irq7(void);
extern void irq8(void);  extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void); extern void irq15(void);
extern void isr128(void);

void (*isr_table[32])(void) = {
    isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
    isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
    isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
    isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
};

void (*irq_table[16])(void) = {
    irq0,  irq1,  irq2,  irq3,  irq4,  irq5,  irq6,  irq7,
    irq8,  irq9,  irq10, irq11, irq12, irq13, irq14, irq15
};

static void idt_set(u32 idx, u64 handler)
{
    idt[idx].off_lo   = (u16)(handler & 0xFFFF);
    idt[idx].selector = 0x08;
    idt[idx].ist      = 0;
    idt[idx].flags    = 0x8E;      /* present, ring0, 64-bit gate */
    idt[idx].off_hi   = (u16)((handler >> 16) & 0xFFFF);
    idt[idx].off_hh   = (u32)(handler >> 32);
    idt[idx].reserved = 0;
}

/* 允许 ring3 触发的门（DPL=3），用于 int 0x80 系统调用 */
static void idt_set_user(u32 idx, u64 handler)
{
    idt_set(idx, handler);
    idt[idx].flags = 0xEE;         /* present, ring3, 64-bit interrupt gate */
}

static const char *const exception_names[32] = {
    "Divide By Zero", "Debug", "NMI", "Breakpoint",
    "Overflow", "Bound Range", "Invalid Opcode", "Device Not Available",
    "Double Fault", "Coprocessor Segment", "Invalid TSS", "Segment Not Present",
    "Stack Fault", "General Protection Fault", "Page Fault", "Reserved",
    "x87 FPU Error", "Alignment Check", "Machine Check", "SIMD FP Error",
    "Virtualization", "Control Protection", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Hypervisor Injection", "VMM Communication", "Security", "Reserved"
};

void kernel_panic(const char *msg, struct regs *r)
{
    cli();
    console_set_color(0x0F, 0x04);
    console_printf("\n*** Fhzfhos KERNEL PANIC: %s ***\n", msg);
    console_printf("int=%u err=0x%x rip=0x%x cs=0x%x rflags=0x%x\n",
                   (u32)r->int_no, (u32)r->err_code,
                   (u32)r->rip, (u32)r->cs, (u32)r->rflags);
    console_printf("System halted. Reset to reboot.\n");

    serial_puts("\n*** Fhzfhos KERNEL PANIC: ");
    serial_puts(msg);
    fhrpc_log("PANIC");
    for (;;) hlt();
}

/* 用户态异常终止：丢弃用户上下文回到内核（实现在 usermode_enter.S） */
extern void kuser_abort_user(void) __attribute__((noreturn));

/* ring3 出错不是内核的错：打印现场，杀掉进程，内核继续跑。
 * 这是"用户/内核隔离真实成立"的关键证据 —— 用户态无论怎么乱来，
 * 只要碰不到 US=0 的页，就不可能把内核拖下水。 */
static void kuser_fault(struct regs *r)
{
    u64 cr2 = 0;
    u32 n = (u32)r->int_no & 31;

    __asm__ volatile("movq %%cr2, %0" : "=r"(cr2));
    klog("USER FAULT vec=%u err=0x%x rip=0x%x%08x cr2=0x%x%08x rsp=0x%x%08x",
         n, (u32)r->err_code,
         (u32)(r->rip >> 32), (u32)r->rip,
         (u32)(cr2 >> 32), (u32)cr2,
         (u32)(r->rsp >> 32), (u32)r->rsp);

    console_set_color(0x0E, 0x00);
    console_printf("\n*** USER FAULT (isolated): %s\n", exception_names[n]);
    console_printf("    rip=0x%x%08x err=0x%x\n",
                   (u32)(r->rip >> 32), (u32)r->rip, (u32)r->err_code);
    console_printf("    cr2=0x%x%08x cs=0x%x cpl=3\n",
                   (u32)(cr2 >> 32), (u32)cr2, (u32)r->cs);
    console_printf("    -> user process killed, kernel alive\n");
    console_set_color(0x0F, 0x00);

    serial_puts("user fault isolated\n");

    /* 两条路径：
     *  - 调度器管理的用户线程（Stage1.7）：按普通线程死亡处理，
     *    记 DEAD、摘出就绪队列、重新调度，其它进程继续跑；
     *  - 独占式 usermode_start()（Stage1.6 老路径）：恢复内核栈返回。 */
    {
        struct thread *t = current_thread();
        console_printf("    pid=%u tid=%u\n",
                       (u32)(t && t->proc ? t->proc->pid : 0),
                       (u32)(t ? t->tid : 0));
        if (t && t->is_user) {
            serial_puts("scheduled user thread killed\n");
            thread_exit();                 /* 不返回 */
        }
    }
    kuser_abort_user();                    /* 不返回 */
}

void interrupt_handler(struct regs *r)
{
    u32 n = (u32)r->int_no;

    if (n < 32) {
        if (n == 3) return;                       /* int3 调试断点 */
        /* 来自 ring3 的异常：进程终止，内核存活 */
        if ((r->cs & 3) == 3) {
            /* Stage1.8.2 按需分页：缺页（err.P=0）且地址在用户堆区间时
             * 补一页就返回，硬件会用同一条指令重试，用户态完全无感。
             * err.P=1 是权限故障，绝不能补页 —— 那是越权访问。 */
            if (n == 14 && !(r->err_code & 1)) {
                u64 cr2 = 0;
                struct thread *t = current_thread();
                u64 *pml4 = (t && t->proc) ? t->proc->pml4 : NULL;
                __asm__ volatile("movq %%cr2, %0" : "=r"(cr2));
                {
                    int frc = paging_user_fault_fix(pml4, cr2);
                    if (frc == 0) return;
                    if (paging_demand_faults() < 4)
                        klog("fault: could not fix cr2=0x%x (rc=%d)",
                             (u32)cr2, frc);
                }
            }
            kuser_fault(r); return;
        }
        kernel_panic(exception_names[n], r);
        return;
    }

    if (n == 32) {
        /* EOI 必须在下一次可能发生线程切换之前发：一旦 scheduler_tick()
         * 把 CPU 切到别的线程，本处理函数要等很久才会回来收尾，PIC 迟迟
         * 收不到 EOI 就再也不来 tick 了。 */
        pic_eoi(0);
        pit_tick();
        /* 进入中断门时 CPU 清了 IF；若在这个上下文里切线程，目标线程
         * （尤其 idle 的 hlt 循环）会带着 IF=0 跑，永远等不到中断。
         * 切之前先开中断。 */
        sti();
        scheduler_tick();          /* 时间片递减 + 用完重调度 */
        return;
    }
    else if (n == 33) keyboard_on_irq();
    else if (n == 44) mouse_on_irq();   /* Stage1.9：IRQ12 PS/2 鼠标 */
    else if (n == 36) fhrpc_on_serial_irq();
    else if (n == 128) {
        /* int 0x80 系统调用：rax=调用号，rdi/rsi/rdx/r10/r8=参数 */
        u64 ret = syscall_dispatch(r->rax, r->rdi, r->rsi,
                                   r->rdx, r->r10, r->r8);
        r->rax = ret;              /* 返回值带回用户态 */
        return;                    /* 不是 IRQ，不发 EOI */
    }

    pic_eoi((u8)(n - 32));
}

void idt_init(void)
{
    u32 i;

    idp.limit = (u16)(sizeof(idt) - 1);
    idp.base  = (u64)&idt;

    for (i = 0; i < 256; i++) idt_set(i, (u64)isr31);
    for (i = 0; i < 32; i++)  idt_set(i, (u64)isr_table[i]);
    for (i = 0; i < 16; i++)  idt_set(32 + i, (u64)irq_table[i]);

    /* 0x80：ring3 可调用的系统调用门 */
    idt_set_user(128, (u64)isr128);

    __asm__ volatile("lidt (%0)" : : "r"(&idp) : "memory");
}