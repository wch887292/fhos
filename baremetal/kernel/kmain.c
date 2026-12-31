#include "kernel.h"

/* ============================================================
 * Fhzfhos Stage0 内核主流程
 * ============================================================ */

#define CMD_LINE_MAX 128

static char cmd_line[CMD_LINE_MAX];
static u32  cmd_len = 0;

void klog(const char *fmt, ...)
{
    char    buf[300];
    va_list ap;
    int     n;

    va_start(ap, fmt);
    n = kvsprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);

    console_printf("%s\n", buf);
    serial_puts(buf);
    serial_puts("\r\n");
    if (n > 0) fhrpc_log(buf);
}

static void print_banner(void)
{
    console_set_color(0x0B, 0x00);
    console_puts("============================================================\n");
    console_puts("   Fhzfhos 0.0.1  (Stage0)   -   FhCode Hybrid OS Foundation\n");
    console_puts("   x86-32 Protected Mode | BIOS Boot | Independent Kernel\n");
    console_puts("============================================================\n");
    console_set_color(0x0F, 0x00);
}

static void do_command(const char *cmd)
{
    if (strcmp(cmd, "help") == 0) {
        console_puts("commands: help  info  mem  ticks  cpu  clear  reboot\n");
    } else if (strcmp(cmd, "info") == 0) {
        char buf[220];
        kernel_status(buf, sizeof(buf));
        console_printf("%s\n", buf);
    } else if (strcmp(cmd, "mem") == 0) {
        pmm_dump_console();
    } else if (strcmp(cmd, "ticks") == 0) {
        console_printf("ticks=%u (approx %u seconds)\n", pit_ticks(), pit_ticks() / 100);
    } else if (strcmp(cmd, "cpu") == 0) {
        u32 a, b, c, d;
        char vendor[13];
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
        memcpy(vendor, &b, 4);
        memcpy(vendor + 4, &d, 4);
        memcpy(vendor + 8, &c, 4);
        vendor[12] = 0;
        console_printf("CPU vendor: %s\n", vendor);
    } else if (strcmp(cmd, "clear") == 0) {
        console_clear();
    } else if (strcmp(cmd, "reboot") == 0) {
        console_puts("rebooting...\n");
        pit_sleep_ms(100);
        outb(0x64, 0xFE);
        for (;;) hlt();
    } else if (strlen(cmd) > 0) {
        console_printf("unknown command: %s\n", cmd);
    }
}

static void handle_key(char c)
{
    if (c == '\n') {
        console_putc('\n');
        cmd_line[cmd_len] = 0;
        do_command(cmd_line);
        cmd_len = 0;
        console_puts("Fhzfhos> ");
    } else if (c == '\b') {
        if (cmd_len > 0) {
            cmd_len--;
            console_putc('\b');
            console_putc(' ');
            console_putc('\b');
        }
    } else if (c >= 32 && c < 127) {
        if (cmd_len < CMD_LINE_MAX - 1) {
            cmd_line[cmd_len++] = c;
            console_putc(c);
        }
    }
}

void kmain(u32 e820_addr)
{
    console_init();
    serial_init();

    print_banner();

    gdt_init();
    klog("GDT loaded");
    idt_init();
    klog("IDT loaded (exceptions + IRQ stubs)");

    pic_init();
    klog("PIC remapped: master=0x20 slave=0x28");

    pit_init(100);
    klog("PIT running at 100Hz");

    keyboard_init();
    klog("PS/2 keyboard ready");

    pmm_init(e820_addr);
    pmm_dump_console();
    klog("PMM ready: %u KB total, %u pages free", pmm_total_kb(), pmm_free_pages());

    fhrpc_init();
    klog("FhRPC channel up on COM1 @115200 8N1");

    sti();
    klog("interrupts enabled - system running");

    console_puts("\nFhzfhos> ");

    for (;;) {
        fhrpc_poll();

        for (;;) {
            int c = keyboard_getchar();
            if (c < 0) break;
            handle_key((char)c);
        }

        __asm__ volatile("hlt");
    }
}