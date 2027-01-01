#include "kernel.h"
#include "vfs.h"
#include "syscall.h"
#include "ahci.h"
#include "usermode.h"
#include "umsched.h"
#include "gfx.h"
#include "wm.h"
#include "mouse.h"

/* ============================================================
 * Fhzfhos kernel64 主流程
 * E820 信息块固定在 0x5000（Stage2 采集）
 * ============================================================ */

#define CMD_LINE_MAX 128

static char cmd_line[CMD_LINE_MAX];
static u32  cmd_len = 0;

/* ---- Stage1.9 启动参数（FAT32 根目录 BOOT.CFG，key=value 每行一条） ---- */
#define BOOT_CFG_MAX 160
static char boot_cfg_text[BOOT_CFG_MAX + 1];
static int  boot_gui  = 0;
static int  boot_mouse = 1;
static int  boot_persist = 0;   /* BOOT.CFG persist=1：跑写盘掉电自检 */
static char boot_autorun[32];  /* BOOT.CFG autorun=NAME.EXE：开机自动跑 PE */

void klog(const char *fmt, ...)
{
    char    buf[300];
    va_list ap;
    int     n;

    va_start(ap, fmt);
    /* 注意：必须用 kvsprintf 接收 va_list。
     * 把 va_list 直接传给变参函数 ksnprintf(...) 会让它被当作
     * 普通参数入栈，格式串拿到的实际是 ap 指针本身，导致
     * 所有多参数日志打印出垃圾地址（曾把 CR3 打成 0x5cd48）。 */
    n = kvsprintf(buf, (int)sizeof(buf), fmt, ap);
    va_end(ap);

    console_printf("%s\n", buf);
    serial_puts(buf);
    serial_puts("\r\n");
    if (n > 0) {
        fhrpc_log(buf);
        wm_log_line(buf);       /* Stage1.9：图形日志面板 */
    }
}

static void print_banner(void)
{
    console_set_color(0x0B, 0x00);
    console_puts("============================================================\n");
    console_puts("   Fhzfhos 0.1.2  (Stage1.8.2) 64-bit LONG MODE\n");
    console_puts("   Independent Kernel | x86-64 | Writable FAT32 | Multi-Process CR3 Switch\n");
    console_puts("============================================================\n");
    console_set_color(0x0F, 0x00);
}

/* 列出根目录（VFS + FAT32 + 块层全链路验证） */
static void do_ls(void)
{
    if (!fat32_mounted()) {
        console_printf("ls: no filesystem mounted\n");
        return;
    }
    fat32_list_root_console();
}

/* 读一个文件并打印（覆盖 AHCI 读扇区 -> FAT32 簇链 -> VFS 缓冲） */
static void do_cat(const char *name)
{
    char buf[256];
    int fd, n, total = 0;

    if (!fat32_mounted()) {
        console_printf("cat: no filesystem mounted\n");
        return;
    }
    fd = vfs_open(name, VFS_READ);
    if (fd < 0) {
        console_printf("cat: %s not found\n", name);
        return;
    }
    console_printf("--- %s (%u bytes) ---\n", name, (u32)vfs_size(fd));
    while ((n = vfs_read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[n] = 0;
        console_puts(buf);
        total += n;
        if (total > 65536) break;
    }
    vfs_close(fd);
    if (total == 0) console_puts("(empty)");
    console_puts("\n--- EOF ---\n");
}

static void do_command(const char *cmd)
{
    if (strcmp(cmd, "help") == 0) {
        console_puts("commands: help  info  mem  disk  ticks  cpu  clear  reboot  user  mp  pe  heap\n");
        console_puts("  user  - launch ring3 test program in its own address space\n");
        console_puts("  mp    - 4 concurrent ring3 processes, scheduler switches CR3\n");
        console_puts("  pe [NAME] - load a PE32+ image from FAT32 (default EXEC.EXE), run at ring3\n");
        console_puts("  heap  - ring3 walks whole 32MB heap, pages faulted in on demand\n");
        console_puts("  ls    - list root directory of the mounted FAT32 volume\n");
        console_puts("  write <NAME> <TEXT> - create/overwrite a file, flushed to disk\n");
        console_puts("  cat <NAME> - dump a file from the mounted volume\n");
        console_puts("  gfx   - switch to linear framebuffer and draw test screen\n");
        console_puts("  desk  - enter Stage1.9 desktop (windows + mouse + keyboard events)\n");
        console_puts("  wm    - print window-manager counters\n");
        console_puts("  bootargs - show BOOT.CFG content and resolved switches\n");
    } else if (strcmp(cmd, "user") == 0) {
        int rc;
        console_puts("launching ring3 user program...\n");
        rc = usermode_start();
        /* 返回 0 = 用户进程已终止、内核已恢复；负值才是启动失败 */
        if (rc < 0)
            console_printf("usermode_start failed: %d\n", rc);
    } else if (strcmp(cmd, "mp") == 0) {
        int rc;
        console_puts("starting concurrent ring3 processes...\n");
        rc = umsched_demo();
        if (rc != 0) console_printf("umsched_demo failed: %d\n", rc);
    } else if (strncmp(cmd, "write ", 6) == 0) {
        /* write <NAME> <TEXT...>：新建或覆盖根目录文件并落盘 */
        char fname[16];
        u32 i = 0;
        const char *rest = cmd + 6;
        const char *p = rest;

        if (!fat32_mounted()) { console_puts("write: no filesystem mounted\n"); return; }
        while (*p && *p != ' ' && i < sizeof(fname) - 1) {
            char ch = *p++;
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            fname[i++] = ch;
        }
        fname[i] = 0;
        while (*p == ' ') p++;
        if (i == 0) { console_puts("usage: write <NAME> <TEXT>\n"); return; }
        fat32_write_file_console(fname, p);
    } else if (strcmp(cmd, "heap") == 0) {
        int rc;
        console_puts("running ring3 heap test (demand paging)...\n");
        rc = umsched_heap_demo();
        if (rc != 0) console_printf("heap: failed rc=%d\n", rc);
    } else if (strcmp(cmd, "pe") == 0 || strncmp(cmd, "pe ", 3) == 0) {
        /* pe [NAME]：缺省 EXEC.EXE，可指定卷上其它映像（如 BIG.EXE） */
        char pename[16];
        const char *src = (cmd[2] == ' ') ? cmd + 3 : "EXEC.EXE";
        u32 i = 0;

        while (*src == ' ') src++;
        while (src[i] && i < sizeof(pename) - 1) {
            char ch = src[i];
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            pename[i++] = ch;
        }
        pename[i] = 0;
        if (i == 0) { console_puts("usage: pe [NAME]\n"); return; }

        console_printf("loading %s (PE32+) from FAT32 volume...\n", pename);
        {
            int rc = umsched_run_pe(pename);
            if (rc != 0) console_printf("pe: failed rc=%d\n", rc);
        }
    } else if (strcmp(cmd, "info") == 0) {
        char buf[220];
        kernel_status(buf, sizeof(buf));
        console_printf("%s\n", buf);
    } else if (strcmp(cmd, "mem") == 0) {
        pmm_dump_console();
    } else if (strcmp(cmd, "disk") == 0) {
        ahci_dump_console();
    } else if (strcmp(cmd, "ls") == 0) {
        do_ls();
    } else if (strncmp(cmd, "cat ", 4) == 0) {
        char up[40];
        u32 i = 0;
        /* FAT32 短名是大小写不敏感的，用户输入统一转大写再查 */
        while (cmd[4 + i] && i < sizeof(up) - 1) {
            char ch = cmd[4 + i];
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            up[i++] = ch;
        }
        up[i] = 0;
        do_cat(up);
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
    } else if (strcmp(cmd, "desk") == 0 || strcmp(cmd, "gui") == 0) {
        /* Stage1.9：进入桌面（图形模式 + 窗口管理器 + 鼠标 + 事件循环） */
        int rc = gfx_init();
        if (rc != 0) { console_printf("desk: gfx init failed %d\n", rc); return; }
        if (!mouse_ready()) {
            int mrc = mouse_init();
            if (mrc == 0) klog("mouse: PS/2 up (IRQ12), cursor at centre");
            else         klog("mouse: init failed rc=%d (keyboard-only)", mrc);
        }
        wm_init();
        console_puts("entering desktop; serial log continues, VGA text console hidden\n");
        wm_run();                      /* 正常不返回 */
    } else if (strcmp(cmd, "wm") == 0) {
        char b[160];
        wm_status_text(b, sizeof(b));
        console_printf("%s\n", b);
    } else if (strcmp(cmd, "bootargs") == 0) {
        console_printf("BOOT.CFG (%u bytes): %s\n",
                       (u32)strlen(boot_cfg_text),
                       boot_cfg_text[0] ? boot_cfg_text : "(none)");
        console_printf("resolved: gui=%d mouse=%d\n", boot_gui, boot_mouse);
    } else if (strcmp(cmd, "gfx") == 0) {
        int rc = gfx_init();
        if (rc == 0) {
            gfx_test_screen();
        } else {
            console_printf("gfx init failed: %d\n", rc);
        }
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

/* 在 FAT32 根目录找 BOOT.CFG 并读进内存；没有则保持控制台模式 */
static void load_boot_cfg(void)
{
    struct vnode node;
    u32 len;
    char *p;

    boot_cfg_text[0] = 0;
    if (!fat32_mounted()) return;
    if (fat32_lookup(fat32_root_cluster(), "BOOT.CFG", &node) != 0) return;
    if (node.type != VNODE_FILE || node.size == 0) return;

    len = fat32_read(&node, 0, boot_cfg_text, BOOT_CFG_MAX);
    if (len > BOOT_CFG_MAX) len = BOOT_CFG_MAX;
    boot_cfg_text[len] = 0;

    /* 去掉换行，便于串口一行显示 */
    for (p = boot_cfg_text; *p; p++)
        if (*p == '\r' || *p == '\n') *p = ';';
}

/* 极简 key=value 解析：找 "key=" 后紧跟数字 */
static int cfg_flag(const char *key, int def)
{
    const char *p = boot_cfg_text;
    u32 klen = (u32)strlen(key);

    while (*p) {
        while (*p == ';' || *p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            while (*v == ' ') v++;
            if (*v == '1' || *v == 'y' || *v == 'Y' || *v == 't' || *v == 'T') return 1;
            if (*v == '0' || *v == 'n' || *v == 'N' || *v == 'f' || *v == 'F') return 0;
            return def;
        }
        while (*p && *p != ';' && *p != '\n') p++;
    }
    return def;
}

/* 取字符串配置项（如 autorun=PERSIST.EXE）；缺失时 out 为空串。
 * FAT 目录里的文件名是大写，故把值里的小写字母统一转大写。 */
static void cfg_str(const char *key, char *out, u32 outsz)
{
    const char *p = boot_cfg_text;
    u32 klen = (u32)strlen(key);
    u32 i;

    if (outsz) out[0] = 0;
    if (!outsz) return;

    while (*p) {
        while (*p == ';' || *p == ' ' || *p == '\t') p++;
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            while (*v == ' ') v++;
            i = 0;
            while (*v && *v != ';' && *v != ' ' && *v != '\t' &&
                   *v != '\r' && *v != '\n' && i + 1 < outsz) {
                char c = *v++;
                if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
                out[i++] = c;
            }
            out[i] = 0;
            return;
        }
        while (*p && *p != ';' && *p != '\n') p++;
    }
}

/* ============================================================
 * 写盘持久化 / 掉电自检（仅 BOOT.CFG: persist=1 触发）
 *
 * 由 tools/persist_test.py 编排两次 QEMU，第二次直接 SIGKILL 模拟掉电：
 *   首次（PTEST.TXT 不存在）：write 首段 + append 次段，立刻回读比对；
 *   重启后（文件已存在）    ：只读回比对，证明 FAT 链 / 目录项 /
 *                            双 FAT / FLUSH CACHE 真的跨重启保留。
 * 结论统一走 klog（COM1），无头脚本据此判定，不依赖 VGA 截图。
 * ============================================================ */
#define PTEST_NAME "PTEST.TXT"
#define PTEST_SEG1 "FHZFHOS-PERSIST-SEG1-0123456789\n"
#define PTEST_SEG2 "FHZFHOS-PERSIST-SEG2-ABCDEFGHIJ\n"
#define PTEST_EXPECT (PTEST_SEG1 PTEST_SEG2)
#define PTEST_BUF_MAX 256

static u32 ptest_fnv1a(const u8 *p, u32 n)
{
    u32 h = 0x811C9DC5u;
    while (n--) {
        h ^= *p++;
        h *= 0x01000193u;
    }
    return h;
}

/* 不用 memcmp：避免依赖项差异，逐字节比较定长缓冲 */
static int ptest_eq(const char *a, const char *b, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

static void run_persist_selftest(void)
{
    static char rbuf[PTEST_BUF_MAX];
    struct vnode vn;
    const u32 exp_len = (u32)strlen(PTEST_EXPECT);
    const u32 exp_crc = ptest_fnv1a((const u8 *)PTEST_EXPECT, exp_len);
    u32 got;

    if (!fat32_mounted()) {
        klog("PERSIST FAIL reason=no-fat32");
        return;
    }

    /* ---- 重启后分支：文件必须已存在且内容完整 ---- */
    if (fat32_lookup(fat32_root_cluster(), PTEST_NAME, &vn) == 0) {
        memset(rbuf, 0, sizeof(rbuf));
        got = fat32_read(&vn, 0, rbuf, exp_len + 1);
        if (vn.size != exp_len || got != exp_len ||
            !ptest_eq(rbuf, PTEST_EXPECT, exp_len)) {
            klog("PERSIST FAIL phase=reboot size=%u got=%u exp=%u "
                 "crc=%08x expcrc=%08x",
                 (u32)vn.size, got, exp_len,
                 ptest_fnv1a((const u8 *)rbuf, got), exp_crc);
            return;
        }
        klog("PERSIST REBOOT_OK size=%u crc=%08x", got, exp_crc);
        return;
    }

    /* ---- 首次分支：新建覆盖写 + 真追加，然后即时回读 ---- */
    {
        int w1, w2;
        klog("PERSIST phase=write");
        w1 = fat32_write_file(PTEST_NAME,
                              (const u8 *)PTEST_SEG1,
                              (u32)strlen(PTEST_SEG1));
        w2 = fat32_append_file(PTEST_NAME,
                               (const u8 *)PTEST_SEG2,
                               (u32)strlen(PTEST_SEG2));
        if (w1 != 0 || w2 != 0) {
            klog("PERSIST FAIL phase=write rc1=%d rc2=%d", w1, w2);
            return;
        }
    }

    if (fat32_lookup(fat32_root_cluster(), PTEST_NAME, &vn) != 0) {
        klog("PERSIST FAIL reason=lookup-after-write");
        return;
    }

    memset(rbuf, 0, sizeof(rbuf));
    got = fat32_read(&vn, 0, rbuf, exp_len + 1);
    if (vn.size != exp_len || got != exp_len ||
        !ptest_eq(rbuf, PTEST_EXPECT, exp_len)) {
        klog("PERSIST FAIL phase=immediate size=%u got=%u exp=%u "
             "crc=%08x expcrc=%08x",
             (u32)vn.size, got, exp_len,
             ptest_fnv1a((const u8 *)rbuf, got), exp_crc);
        return;
    }

    klog("PERSIST WRITE_OK size=%u crc=%08x", got, exp_crc);
}

void kmain64(void)
{
    console_init();
    serial_init();

    print_banner();

    gdt_init();
    klog("GDT loaded (64-bit descriptors)");
    idt_init();
    klog("IDT loaded (exceptions + IRQ stubs)");

    pic_init();
    klog("PIC remapped: master=0x20 slave=0x28");

    pit_init(100);
    klog("PIT running at 100Hz");

    keyboard_init();
    klog("PS/2 keyboard ready");

    /* Stage1.9：鼠标在进图形模式前初始化（8042 与显示模式无关） */
    {
        int mrc = mouse_init();
        if (mrc == 0) klog("mouse: PS/2 device ready (IRQ12 armed)");
        else          klog("mouse: not detected (rc=%d), keyboard-only", mrc);
    }

    pmm_init(0x5000);
    pmm_dump_console();

    paging_init();
    /* 清掉引导阶段可能遗留的 US 位，内核空间对 ring3 一律关闭 */
    paging_kernel_space_lock();
    klog("paging: full identity map installed, kernel space locked (US=0)");

    {
        int arc = ahci_init();
        if (arc == 0)
            klog("ahci: SATA drive ready, sectors=%u (%u MB)",
                 (u32)ahci_sector_count(),
                 (u32)(ahci_sector_count() / 2048));
        else
            klog("ahci: no usable SATA device (rc=%d)", arc);
    }

    sched_init();
    klog("scheduler: idle thread started");

    syscall_init();
    klog("syscall: SYSCALL/SYSRET path enabled (Nt table loaded)");

    {
        int mrc = fat32_mount();
        if (mrc == 0)
            klog("vfs: FAT32 volume mounted");
        else if (!ahci_present())
            klog("vfs: no block device, filesystem not mounted");
        else
            klog("vfs: mount rejected (rc=%d) - not a FAT32 volume", mrc);
    }

    fhrpc_init();
    klog("FhRPC channel up on COM1 @115200 8N1");

    load_boot_cfg();
    boot_gui   = cfg_flag("gui",   0);
    boot_mouse = cfg_flag("mouse", 1);
    boot_persist = cfg_flag("persist", 0);
    cfg_str("autorun", boot_autorun, sizeof(boot_autorun));
    if (boot_cfg_text[0])
        klog("boot: BOOT.CFG found (%u bytes) gui=%d mouse=%d",
             (u32)strlen(boot_cfg_text), boot_gui, boot_mouse);
    else
        klog("boot: no BOOT.CFG, staying on text console");

    sti();
    klog("interrupts enabled - system running in long mode");

    /* 掉电持久化自检（测试数据盘 BOOT.CFG 显式打开，正常盘不触发） */
    if (boot_persist)
        run_persist_selftest();

    /* Stage1.11：开机自动运行指定 PE（BOOT.CFG autorun=NAME.EXE）。
     * umsched_run_pe 阻塞到该 PE 退出；无人值守跑用户态写文件验收用。 */
    if (boot_autorun[0]) {
        int arc;
        klog("autorun: %s", boot_autorun);
        arc = umsched_run_pe(boot_autorun);
        klog("autorun: %s finished rc=%d", boot_autorun, arc);
    }

    if (boot_gui) {
        int rc = gfx_init();
        if (rc == 0) {
            klog("boot: gui=1, entering desktop");
            wm_init();
            wm_run();                  /* 自动进桌面，正常不返回 */
        } else {
            klog("boot: gui=1 but framebuffer init failed rc=%d", rc);
        }
    }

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