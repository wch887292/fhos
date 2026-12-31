#include "kernel.h"

struct idt_entry {
    u16 off_lo;
    u16 selector;
    u8  zero;
    u8  flags;
    u16 off_hi;
} __attribute__((packed));

struct idt_ptr {
    u16 limit;
    u32 base;
} __attribute__((packed));

struct regs {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;
    u32 int_no, err_code;
    u32 eip, cs, eflags;
};

static struct idt_entry idt[256];
static struct idt_ptr   idp;

/* 桩函数声明 */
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

static void idt_set(u32 idx, u32 handler)
{
    idt[idx].off_lo   = (u16)(handler & 0xFFFF);
    idt[idx].off_hi   = (u16)((handler >> 16) & 0xFFFF);
    idt[idx].selector = 0x08;
    idt[idx].zero     = 0;
    idt[idx].flags    = 0x8E;      /* present, ring0, 32bit interrupt gate */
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
    console_printf("int=%u err=0x%x eip=0x%x cs=0x%x eflags=0x%x\n",
                   r->int_no, r->err_code, r->eip, r->cs, r->eflags);
    console_printf("System halted. Reset to reboot.\n");

    serial_puts("\n*** Fhzfhos KERNEL PANIC: ");
    serial_puts(msg);
    fhrpc_log("PANIC");
    for (;;) hlt();
}

void interrupt_handler(struct regs *r)
{
    u32 n = r->int_no;

    if (n < 32) {
        if (n == 3) return;                       /* int3 调试断点，忽略 */
        kernel_panic(exception_names[n], r);
        return;
    }

    if (n == 32) {                                /* PIT */
        pit_tick();
    } else if (n == 33) {                         /* PS/2 键盘 */
        keyboard_on_irq();
    } else if (n == 36) {                         /* COM1 */
        fhrpc_on_serial_irq();
    }

    pic_eoi((u8)(n - 32));
}

void idt_init(void)
{
    u32 i;

    idp.limit = (u16)(sizeof(idt) - 1);
    idp.base  = (u32)&idt;

    for (i = 0; i < 256; i++) idt_set(i, (u32)isr31);
    for (i = 0; i < 32; i++)  idt_set(i, (u32)isr_table[i]);
    for (i = 0; i < 16; i++)  idt_set(32 + i, (u32)irq_table[i]);

    __asm__ volatile("lidt (%0)" : : "r"(&idp) : "memory");
}