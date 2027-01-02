#include "kernel.h"
#include "vfs.h"
#include "syscall.h"
#include "ahci.h"
#include "usermode.h"
#include "umsched.h"
#include "gfx.h"
#include "wm.h"
#include "mouse.h"
#include "fs.h"
#include "surf.h"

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
static int  boot_surfdemo = 0; /* Stage2.2f1：桌面 + 离屏表面合成自检 */
static int  boot_pewindow = 0; /* Stage2.2f1b：autorun PE 合成进桌面窗口 */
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

    /* console_printf 已在 Stage2.0 底层镜像到 COM1，无需再 serial_puts，
     * 否则串口每行日志会出现两次。 */
    console_printf("%s\n", buf);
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

/* 列目录（Stage2.0：可带路径，缺省列当前工作目录） */
static void do_ls(const char *path)
{
    if (!fat32_mounted()) {
        console_printf("ls: no filesystem mounted\n");
        return;
    }
    fs_list_console(path);
}

/* 读一个文件并打印（覆盖 AHCI 读扇区 -> FAT32 簇链 -> VFS/fs 路径解析） */
static void do_cat(const char *path)
{
    char buf[256];
    int fd, n, total = 0;

    if (!fat32_mounted()) {
        console_printf("cat: no filesystem mounted\n");
        return;
    }
    fd = vfs_open(path, VFS_READ);
    if (fd < 0) {
        console_printf("cat: %s: %s\n", path,
                       fd == -2 ? "is a directory" : fs_strerror(FS_ERR_NOENT));
        return;
    }
    console_printf("--- %s (%u bytes) ---\n", path, (u32)vfs_size(fd));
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

/* 从命令行提取一个 token（跳过前导空格，读到空格为止）。
 * 返回指向 token 之后位置的指针（可能指向空格或结尾），token 以 0 结尾。 */
static const char *extract_token(const char *p, char *out, u32 outsz)
{
    u32 i = 0;
    while (*p == ' ') p++;
    while (*p && *p != ' ' && i + 1 < outsz)
        out[i++] = *p++;
    out[i] = 0;
    return p;
}

/* 统一打印 fs_* 失败原因 */
static void fs_fail(const char *verb, const char *path, int rc)
{
    console_printf("%s %s: %s (rc=%d)\n", verb, path ? path : "",
                   fs_strerror(rc), rc);
}

static void do_command(const char *cmd)
{
    if (strcmp(cmd, "help") == 0) {
        console_puts("commands: help  info  mem  disk  ticks  cpu  clear  reboot  user  mp  pe  heap\n");
        console_puts("  user  - launch ring3 test program in its own address space\n");
        console_puts("  mp    - 4 concurrent ring3 processes, scheduler switches CR3\n");
        console_puts("  pe [NAME] - load a PE32+ image from FAT32 (default EXEC.EXE), run at ring3\n");
        console_puts("  heap  - ring3 walks whole 32MB heap, pages faulted in on demand\n");
        console_puts("  ls [PATH] - list a directory (default: cwd)\n");
        console_puts("  cd PATH / pwd - change/print working directory\n");
        console_puts("  mkdir PATH / rmdir PATH - create/remove a directory\n");
        console_puts("  del PATH - delete a file; ren OLD NEW - rename/move\n");
        console_puts("  write PATH TEXT - overwrite; add PATH TEXT - append\n");
        console_puts("  trunc PATH SIZE - shrink/grow a file to SIZE bytes\n");
        console_puts("  cat PATH - dump a file (subdirectories supported)\n");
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
    } else if (strncmp(cmd, "write ", 6) == 0 ||
               strncmp(cmd, "add ", 4) == 0) {
        /* write/add <PATH> <TEXT...>：覆盖写或真追加，支持子目录路径 */
        int append_mode = (cmd[0] == 'a');
        char path[48];
        const char *p;
        int rc;

        if (!fat32_mounted()) { console_puts("write: no filesystem mounted\n"); return; }
        p = extract_token(cmd + (append_mode ? 4 : 6), path, sizeof(path));
        while (*p == ' ') p++;
        if (path[0] == 0 || *p == 0) {
            console_puts(append_mode ? "usage: add <PATH> <TEXT>\n"
                                     : "usage: write <PATH> <TEXT>\n");
            return;
        }
        rc = append_mode ? fs_append(path, (const u8 *)p, (u32)strlen(p))
                         : fs_write(path, (const u8 *)p, (u32)strlen(p));
        if (rc != FS_OK)
            fs_fail(append_mode ? "add" : "write", path, rc);
        else
            console_printf("%s: %u bytes -> %s\n",
                            append_mode ? "appended" : "wrote",
                            (u32)strlen(p), path);
    } else if (strncmp(cmd, "mkdir ", 6) == 0 ||
               strncmp(cmd, "md ", 3) == 0) {
        char path[48];
        const char *arg = (cmd[1] == 'd' && cmd[2] == ' ') ? cmd + 3 : cmd + 6;
        extract_token(arg, path, sizeof(path));
        if (!path[0]) { console_puts("usage: mkdir <PATH>\n"); return; }
        { int rc = fs_mkdir(path);
          if (rc != FS_OK) fs_fail("mkdir", path, rc);
          else console_printf("mkdir ok: %s\n", path); }
    } else if (strncmp(cmd, "rmdir ", 6) == 0 ||
               strncmp(cmd, "rd ", 3) == 0) {
        char path[48];
        const char *arg = (cmd[1] == 'd' && cmd[2] == ' ') ? cmd + 3 : cmd + 6;
        extract_token(arg, path, sizeof(path));
        if (!path[0]) { console_puts("usage: rmdir <PATH>\n"); return; }
        { int rc = fs_rmdir(path);
          if (rc != FS_OK) fs_fail("rmdir", path, rc);
          else console_printf("rmdir ok: %s\n", path); }
    } else if (strncmp(cmd, "del ", 4) == 0 ||
               strncmp(cmd, "rm ", 3) == 0) {
        char path[48];
        const char *arg = (cmd[1] == 'm') ? cmd + 3 : cmd + 4;
        extract_token(arg, path, sizeof(path));
        if (!path[0]) { console_puts("usage: del <PATH>\n"); return; }
        { int rc = fs_unlink(path);
          if (rc != FS_OK) fs_fail("del", path, rc);
          else console_printf("deleted: %s\n", path); }
    } else if (strncmp(cmd, "ren ", 4) == 0 ||
               strncmp(cmd, "mv ", 3) == 0) {
        char oldp[48], newp[48];
        const char *p = cmd + ((cmd[1] == 'v') ? 3 : 4);
        p = extract_token(p, oldp, sizeof(oldp));
        p = extract_token(p, newp, sizeof(newp));
        if (!oldp[0] || !newp[0]) {
            console_puts("usage: ren <OLD> <NEW>\n");
            return;
        }
        { int rc = fs_rename(oldp, newp);
          if (rc != FS_OK) fs_fail("ren", oldp, rc);
          else console_printf("renamed: %s -> %s\n", oldp, newp); }
    } else if (strncmp(cmd, "cd ", 3) == 0 ||
               strncmp(cmd, "chdir ", 6) == 0) {
        char path[48];
        const char *arg = (cmd[2] == ' ') ? cmd + 3 : cmd + 6;
        extract_token(arg, path, sizeof(path));
        if (!path[0]) { console_printf("%s\n", fs_cwd_path()); return; }
        { int rc = fs_chdir(path);
          if (rc != FS_OK) fs_fail("cd", path, rc);
          else console_printf("cwd=%s\n", fs_cwd_path()); }
    } else if (strcmp(cmd, "pwd") == 0) {
        console_printf("%s\n", fs_cwd_path());
    } else if (strncmp(cmd, "trunc ", 6) == 0) {
        char path[48], szbuf[16];
        u64 newsize = 0;
        const char *p = extract_token(cmd + 6, path, sizeof(path));
        extract_token(p, szbuf, sizeof(szbuf));
        if (!path[0] || !szbuf[0]) {
            console_puts("usage: trunc <PATH> <SIZE>\n");
            return;
        }
        for (u32 i = 0; szbuf[i]; i++) {
            if (szbuf[i] < '0' || szbuf[i] > '9') { newsize = (u64)-1; break; }
            newsize = newsize * 10 + (u64)(szbuf[i] - '0');
        }
        { int rc = fs_truncate(path, newsize);
          if (rc != FS_OK) fs_fail("trunc", path, rc);
          else console_printf("truncated %s to %u bytes\n", path, (u32)newsize); }
    } else if (strncmp(cmd, "ls", 2) == 0 &&
               (cmd[2] == 0 || cmd[2] == ' ')) {
        char path[48];
        path[0] = 0;
        if (cmd[2] == ' ') extract_token(cmd + 3, path, sizeof(path));
        do_ls(path[0] ? path : NULL);
    } else if (strncmp(cmd, "cat ", 4) == 0) {
        char path[48];
        extract_token(cmd + 4, path, sizeof(path));
        if (!path[0]) console_puts("usage: cat <PATH>\n");
        else          do_cat(path);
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

/* Stage2.2f1：多窗合成第一刀的可见自检。
 * 真 wm 桌面先整屏合成，再把一张"PE 后备表面"（离屏 surf）blit 到固定
 * 窗口位置并描边，证明桌面与外部像素表面能同屏共存、裁剪/颜色/文字正确。
 * 此时尚未接 PE GDI 重定向与并发调度（f1b/f1c），内容由内核绘制。 */
#define SURF_WIN_X 212
#define SURF_WIN_Y 140
#define SURF_WIN_W 600
#define SURF_WIN_H 360

static void run_surf_demo(void)
{
    void *mem;
    struct surf pe;

    mem = pmm_alloc_2m();     /* 600*360*4 ≈ 844KB，一块 2MB 足够且物理连续 */
    if (!mem) {
        klog("SURF_DEMO_FAIL no surface memory");
        return;
    }

    surf_init(&pe, (u32 *)mem, SURF_WIN_W, SURF_WIN_H, SURF_WIN_W * 4u);
    surf_clear(&pe, GFX_WHITE);

    /* 标题栏 + 客户区文字 + 两个色块（坐标均为窗口表面内坐标） */
    surf_fill_rect(&pe, 0, 0, SURF_WIN_W, 32, GFX_BLUE);
    surf_text(&pe, 14, 9, "Fhzfhos Stage2.2f PE Surface",
              GFX_WHITE, GFX_BLUE);
    surf_text(&pe, 20, 58,
              "offscreen back buffer -> compositor blit",
              0x00202020u, GFX_WHITE);

    surf_fill_rect(&pe, 24, 96, 150, 84, GFX_RED);
    surf_text(&pe, 60, 130, "RED", GFX_WHITE, GFX_RED);
    surf_fill_rect(&pe, 194, 96, 150, 84, GFX_GREEN);
    surf_text(&pe, 240, 130, "GREEN", GFX_WHITE, GFX_GREEN);

    surf_text(&pe, 20, 220, "same screen as the kernel WM desktop,",
              0x00202020u, GFX_WHITE);
    surf_text(&pe, 20, 242, "clipped and composited by surf_blit/gfx_blit.",
              0x00202020u, GFX_WHITE);
    surf_text(&pe, 20, 318, "Stage2.2f1 surface/compositor foundation",
              GFX_GRAY, GFX_WHITE);

    /* 先画真桌面，再叠加 PE 表面窗口与外框 */
    wm_init();
    gfx_blit_pixels(SURF_WIN_X, SURF_WIN_Y, pe.px,
                    SURF_WIN_W, SURF_WIN_H, SURF_WIN_W * 4u);
    gfx_frame_rect(SURF_WIN_X - 1, SURF_WIN_Y - 1,
                   SURF_WIN_W + 2, SURF_WIN_H + 2, GFX_BLACK);

    klog("SURF_DEMO_READY %dx%d at %d,%d",
         SURF_WIN_W, SURF_WIN_H, SURF_WIN_X, SURF_WIN_Y);

    /* 静态呈现：测试脚本截图后下电；不进入调度/wm_run。 */
    for (;;)
        __asm__ volatile("hlt");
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
        if (mrc == 0) {
            fs_init();
            klog("vfs: FAT32 volume mounted, cwd=\\ (Stage2.0 paths)");
        }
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
    boot_surfdemo = cfg_flag("surfdemo", 0);
    boot_pewindow = cfg_flag("pewindow", 0);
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

    /* Stage2.2：图形模式提前初始化。gui=1 且 autorun 是 GUI PE 时，
     * PE 的 GetDC/FillRect/TextOut 依赖帧缓冲已 modeset（GDI 调用本身不
     * 懒初始化显卡）；文本验收盘 gui=0，这里不触发，行为与之前一致。 */
    if (boot_gui && !gfx_ready()) {
        int grc = gfx_init();
        if (grc == 0)
            klog("boot: graphics initialized before autorun");
        else
            klog("boot: gui=1 gfx_init failed rc=%d", grc);
    }

    /* Stage2.2f1：合成表面自检（独立开关，呈现后挂住供截图） */
    if (boot_surfdemo) {
        if (gfx_ready()) {
            klog("boot: surfdemo=1, compositor surface demo");
            run_surf_demo();   /* 不返回 */
        }
        klog("boot: surfdemo=1 but framebuffer unavailable");
    }

    /* Stage1.11：开机自动运行指定 PE（BOOT.CFG autorun=NAME.EXE）。
     * umsched_run_pe 阻塞到该 PE 退出；无人值守跑用户态写文件验收用。 */
    if (boot_autorun[0]) {
        int arc;
        klog("autorun: %s", boot_autorun);

        /* Stage2.2f1b：先把 wm 桌面画出来，再让 PE 的 GDI 重定向进窗口表面，
         * ReleaseDC 时合成到桌面之上。PE 退出后关闭重定向，下面 wm_init 会
         * 整屏重绘并进入交互桌面（与 Stage2.2d 的串行交接一致）。 */
        if (boot_pewindow && boot_gui && gfx_ready()) {
            klog("boot: pewindow=1, composite autorun PE into a desktop window");
            wm_init();
            sys_gdi_set_window_mode(1);
        }

        arc = umsched_run_pe(boot_autorun);
        sys_gdi_set_window_mode(0);
        klog("autorun: %s finished rc=%d", boot_autorun, arc);
    }

    if (boot_gui) {
        if (gfx_ready()) {
            klog("boot: gui=1, entering desktop");
            wm_init();
            wm_run();                  /* 自动进桌面，正常不返回 */
        } else {
            klog("boot: gui=1 but framebuffer unavailable");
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