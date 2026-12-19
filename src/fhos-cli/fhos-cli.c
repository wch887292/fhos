/*
 * fhos-cli.c - fhos 统一集成入口实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本文件实现 fhos-cli 的自检与命令行入口：
 *   - fhos_cli_doctor：依次执行 kernel、pkg-dep、desktop、win-pe、
 *     harmony 五项自检，汇总统计 pass/fail/skip 数量；
 *   - fhos_cli_run：解析 version / doctor / help 子命令并执行；
 *   - 错误码与自检状态的字符串转换函数。
 *
 * 链接约束：fhos-pkg.c 与 fhos-win.c 内部含 main 函数，本可执行文件
 * 只链入 fhos-dep.c、fhos-pe.c、fhos-hap.c、fhos-desktop.c、
 * fhos-kernel.c 这五个无 main 的实现文件。
 *
 * 目标平台：Windows MinGW gcc，C99，仅 C 标准库，不依赖第三方库。
 */

#include "fhos-cli.h"

#include "../fhos-kernel/fhos-kernel.h"
#include "../fhos-pkg/fhos-pkg.h"
#include "../fhos-win/fhos-win.h"
#include "../fhos-harmony/fhos-harmony.h"
#include "../../desktop/fhos-desktop.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 自检项数量上限，与 FhosDoctorReport.items 容量一致 */
#define FHOS_CLI_ITEM_MAX 8u

/* ------------------------------------------------------------------ */
/* 辅助：向自检报告追加一条自检项                                        */
/* ------------------------------------------------------------------ */

static void fhos_cli_add_item(FhosDoctorReport *report,
                              const char *name,
                              FhosCheckStatus status,
                              const char *detail)
{
    FhosCheckItem *item;

    if (report == NULL || name == NULL || detail == NULL) {
        return;
    }
    if (report->item_count >= FHOS_CLI_ITEM_MAX) {
        return;
    }

    item = &report->items[report->item_count];
    snprintf(item->name, sizeof(item->name), "%s", name);
    item->status = status;
    snprintf(item->detail, sizeof(item->detail), "%s", detail);
    report->item_count++;

    if (status == FHOS_CHECK_PASS) {
        report->pass_count++;
    } else if (status == FHOS_CHECK_FAIL) {
        report->fail_count++;
    } else {
        report->skip_count++;
    }
}

/* ------------------------------------------------------------------ */
/* 字符串转换函数                                                       */
/* ------------------------------------------------------------------ */

const char *fhos_cli_result_str(FhosCliResult r)
{
    switch (r) {
    case FHOS_CLI_OK:
        return "OK";
    case FHOS_CLI_ERR_INVALID_ARG:
        return "ERR_INVALID_ARG";
    case FHOS_CLI_ERR_NO_MEMORY:
        return "ERR_NO_MEMORY";
    case FHOS_CLI_ERR_LIMIT:
        return "ERR_LIMIT";
    case FHOS_CLI_ERR_NOT_FOUND:
        return "ERR_NOT_FOUND";
    case FHOS_CLI_ERR_INTERNAL:
        return "ERR_INTERNAL";
    case FHOS_CLI_ERR_CHECK_FAILED:
        return "ERR_CHECK_FAILED";
    default:
        return "UNKNOWN";
    }
}

const char *fhos_cli_check_status_str(FhosCheckStatus s)
{
    switch (s) {
    case FHOS_CHECK_PASS:
        return "PASS";
    case FHOS_CHECK_FAIL:
        return "FAIL";
    case FHOS_CHECK_SKIP:
        return "SKIP";
    default:
        return "UNKNOWN";
    }
}

/* ------------------------------------------------------------------ */
/* 自检项 1：kernel 内核冒烟                                            */
/* ------------------------------------------------------------------ */

/* 自检用系统调用处理器：固定返回 42，用于验证注册与分发链路 */
static int fhos_cli_kernel_smoke_handler(long arg)
{
    (void)arg;
    return 42;
}

static void fhos_cli_check_kernel(FhosDoctorReport *report)
{
    FhosKernel kernel;
    FhosKernelResult rc;
    int pid1 = -1;
    int pid2 = -1;
    int next_pid = -1;
    int out_result = 0;

    rc = fhos_kernel_init(&kernel);
    if (rc != FHOS_KERNEL_OK) {
        fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                          "内核初始化失败");
        return;
    }

    rc = fhos_process_create(&kernel, "smoke-a", 5, &pid1);
    if (rc != FHOS_KERNEL_OK) {
        fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                          "创建进程 smoke-a 失败");
        return;
    }

    rc = fhos_process_create(&kernel, "smoke-b", 9, &pid2);
    if (rc != FHOS_KERNEL_OK) {
        fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                          "创建进程 smoke-b 失败");
        return;
    }

    rc = fhos_sched_next(&kernel, &next_pid);
    if (rc != FHOS_KERNEL_OK) {
        fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                          "调度器未选出下一个进程");
        return;
    }

    {
        FhosMemBlock *block = NULL;
        rc = fhos_mem_alloc(&kernel, 256, &block);
        if (rc != FHOS_KERNEL_OK) {
            fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                              "内存分配失败");
            return;
        }
        {
            unsigned long base = block->base;
            rc = fhos_mem_free(&kernel, base);
            if (rc != FHOS_KERNEL_OK) {
                fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                                  "内存释放失败");
                return;
            }
        }
    }

    {
        rc = fhos_syscall_register(&kernel, 100, "smoke",
                                   fhos_cli_kernel_smoke_handler);
        if (rc != FHOS_KERNEL_OK) {
            fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                              "系统调用注册失败");
            return;
        }

        rc = fhos_syscall_dispatch(&kernel, 100, 0, &out_result);
        if (rc != FHOS_KERNEL_OK || out_result != 42) {
            fhos_cli_add_item(report, "kernel", FHOS_CHECK_FAIL,
                              "系统调用分发结果不符合预期");
            return;
        }
    }

    fhos_cli_add_item(report, "kernel", FHOS_CHECK_PASS,
                      "内核进程、调度、内存、系统调用冒烟全部通过");
}

/* ------------------------------------------------------------------ */
/* 自检项 2：pkg-dep 依赖解析冒烟                                       */
/* ------------------------------------------------------------------ */

static void fhos_cli_check_pkg_dep(FhosDoctorReport *report)
{
    /* a 依赖 b，b 依赖 c，拓扑序应为 c、b、a */
    static const char *deps_b[] = { "c" };
    static const char *deps_a[] = { "b" };
    static const FhosPkgPackage packages[] = {
        { "a", "1.0.0", deps_a, 1 },
        { "b", "1.0.0", deps_b, 1 },
        { "c", "1.0.0", NULL, 0 },
    };
    FhosDepGraph graph;
    FhosPkgResult rc;
    int order_ok = 0;

    graph.packages = packages;
    graph.package_count = sizeof(packages) / sizeof(packages[0]);
    graph.order = NULL;
    graph.order_count = 0;

    rc = fhos_dep_resolve(&graph);
    if (rc == FHOS_PKG_OK && graph.order_count == 3 &&
        graph.order != NULL) {
        order_ok = (strcmp(graph.order[0], "c") == 0 &&
                    strcmp(graph.order[1], "b") == 0 &&
                    strcmp(graph.order[2], "a") == 0);
    }
    fhos_dep_graph_free(&graph);

    if (rc == FHOS_PKG_OK && order_ok) {
        fhos_cli_add_item(report, "pkg-dep", FHOS_CHECK_PASS,
                          "线性依赖图 a->b->c 拓扑序 c、b、a 正确");
    } else {
        fhos_cli_add_item(report, "pkg-dep", FHOS_CHECK_FAIL,
                          "依赖解析失败或拓扑序不符合预期");
    }
}

/* ------------------------------------------------------------------ */
/* 自检项 3：desktop 桌面冒烟                                           */
/* ------------------------------------------------------------------ */

static void fhos_cli_check_desktop(FhosDoctorReport *report)
{
    FhosDesktop desktop;
    FhosDesktopResult rc;
    FhosWindow *win = NULL;
    int window_id = -1;

    rc = fhos_desktop_create(&desktop, 4, 4);
    if (rc != FHOS_DESKTOP_OK) {
        fhos_cli_add_item(report, "desktop", FHOS_CHECK_FAIL,
                          "桌面初始化失败");
        return;
    }

    rc = fhos_desktop_add_window(&desktop, "smoke-win", 100, 80, 320, 240,
                                 &win);
    if (rc != FHOS_DESKTOP_OK || win == NULL) {
        fhos_desktop_destroy(&desktop);
        fhos_cli_add_item(report, "desktop", FHOS_CHECK_FAIL,
                          "添加窗口失败");
        return;
    }
    window_id = win->window_id;

    if (desktop.taskbar_count != 1 ||
        strcmp(desktop.taskbar_items[0].label, "smoke-win") != 0) {
        fhos_desktop_destroy(&desktop);
        fhos_cli_add_item(report, "desktop", FHOS_CHECK_FAIL,
                          "任务栏项未正确生成");
        return;
    }

    rc = fhos_desktop_close_window(&desktop, window_id);
    if (rc != FHOS_DESKTOP_OK) {
        fhos_desktop_destroy(&desktop);
        fhos_cli_add_item(report, "desktop", FHOS_CHECK_FAIL,
                          "关闭窗口失败");
        return;
    }

    fhos_desktop_destroy(&desktop);
    fhos_cli_add_item(report, "desktop", FHOS_CHECK_PASS,
                      "桌面窗口增删与任务栏项生成冒烟通过");
}

/* ------------------------------------------------------------------ */
/* 自检项 4：win-pe PE 解析冒烟                                         */
/* ------------------------------------------------------------------ */

/*
 * 构造最小合法 PE32 内存映像：DOS 头 + PE 签名 + COFF 头 + 可选头 + 空节表。
 * 缓冲区布局与 src/fhos-win/tests/test-pe.c 的合成方式保持一致。
 */
/* 小端写入辅助（与 src/fhos-win/tests/test-pe.c 一致） */
static void fhos_cli_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void fhos_cli_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void fhos_cli_put_u64(uint8_t *p, uint64_t v)
{
    size_t i;
    for (i = 0; i < 8; i++) {
        p[i] = (uint8_t)((v >> (8 * i)) & 0xFF);
    }
}


/*
 * 构造最小合法 PE32+ 内存映像：布局与 src/fhos-win/tests/test-pe.c
 * 的合成方式完全一致（AMD64、可选头 96 字节、.text 与 .data 两节）。
 */
static int fhos_cli_pe_image_build(uint8_t *buf, size_t size)
{
    size_t pe_offset = 0x40;
    size_t opt_offset = pe_offset + 4 + 20;  /* PE 签名 + IMAGE_FILE_HEADER */
    size_t section_offset = opt_offset + 96;  /* 可选头 96 字节 */
    size_t total = section_offset + 2 * 40;   /* 2 个节表项 */

    if (buf == NULL || size < total) {
        return -1;
    }

    memset(buf, 0, size);

    /* DOS 头 */
    buf[0] = 'M';
    buf[1] = 'Z';
    fhos_cli_put_u32(buf + 0x3C, (uint32_t)pe_offset);

    /* PE 签名 */
    buf[pe_offset] = 'P';
    buf[pe_offset + 1] = 'E';
    buf[pe_offset + 2] = 0;
    buf[pe_offset + 3] = 0;

    /* IMAGE_FILE_HEADER（字段偏移相对 IFILE 起点 = pe_offset + 4） */
    fhos_cli_put_u16(buf + pe_offset + 4 + 0, 0x8664);   /* machine = AMD64 */
    fhos_cli_put_u16(buf + pe_offset + 4 + 2, 2);        /* section_count = 2 */
    fhos_cli_put_u16(buf + pe_offset + 4 + 16, 96);      /* SizeOfOptionalHeader */
    fhos_cli_put_u16(buf + pe_offset + 4 + 18, 0x0022);  /* Characteristics */

    /* 可选头（PE32+） */
    fhos_cli_put_u16(buf + opt_offset, 0x020B);          /* PE32+ magic */
    fhos_cli_put_u32(buf + opt_offset + 16, 0x1000);    /* AddressOfEntryPoint */
    fhos_cli_put_u64(buf + opt_offset + 24, 0x140000000ULL); /* ImageBase */

    /* 节表：.text 与 .data */
    memcpy(buf + section_offset, ".text", 5);
    fhos_cli_put_u32(buf + section_offset + 8, 0x200);
    fhos_cli_put_u32(buf + section_offset + 12, 0x1000);
    fhos_cli_put_u32(buf + section_offset + 16, 0x200);
    fhos_cli_put_u32(buf + section_offset + 20, 0x200);
    fhos_cli_put_u32(buf + section_offset + 36, 0x60000020);

    memcpy(buf + section_offset + 40, ".data", 5);
    fhos_cli_put_u32(buf + section_offset + 40 + 8, 0x100);
    fhos_cli_put_u32(buf + section_offset + 40 + 12, 0x2000);
    fhos_cli_put_u32(buf + section_offset + 40 + 16, 0x100);
    fhos_cli_put_u32(buf + section_offset + 40 + 20, 0x400);
    fhos_cli_put_u32(buf + section_offset + 40 + 36, 0xC0000040);

    return 0;
}

static void fhos_cli_check_win_pe(FhosDoctorReport *report)
{
    uint8_t buf[0x200];
    FhosPeImage image;
    FhosWinResult rc;
    int build_ok;

    build_ok = fhos_cli_pe_image_build(buf, sizeof(buf));
    if (build_ok != 0) {
        fhos_cli_add_item(report, "win-pe", FHOS_CHECK_SKIP,
                          "纯标准库下无法合成最小 PE32 内存映像，跳过该项");
        return;
    }

    rc = fhos_pe_parse(buf, sizeof(buf), &image);
    if (rc != FHOS_WIN_OK) {
        fhos_cli_add_item(report, "win-pe", FHOS_CHECK_FAIL,
                          "最小 PE32 内存映像解析失败");
        return;
    }

    fhos_pe_image_free(&image);
    fhos_cli_add_item(report, "win-pe", FHOS_CHECK_PASS,
                      "最小 PE32 内存映像解析冒烟通过");
}

/* ------------------------------------------------------------------ */
/* 自检项 5：harmony HAP 解析冒烟                                       */
/* ------------------------------------------------------------------ */

/*
 * 构造最小 stored 条目 ZIP 缓冲：
 *   [本地文件头][文件名][文件数据][中央目录][中央目录结束记录]
 * 布局与 src/fhos-harmony/tests/test-hap.c 的合成方式保持一致，
 * 使用固定偏移与 CRC，解析器按偏移读取，不校验真实 CRC。
 */
/*
 * 构造最小 HAP（ZIP 容器）：仅写 config.json 的本地文件头 + 文件名 + 内容，
 * 布局与 src/fhos-harmony/tests/test-hap.c 的 build_local_entry 一致。
 * fhos_hap_parse 通过扫描本地文件头定位 config.json，不依赖中央目录/EOCD。
 * 返回写入的有效字节数（供调用方传给 fhos_hap_parse 的 data_len）。
 */
static size_t fhos_cli_hap_zip_write(uint8_t *buf, size_t size)
{
    static const char *cfg_name = "config.json";
    static const char *cfg_data =
        "{ \"app\": { \"bundleName\": \"com.fhos.demo\","
        " \"versionName\": \"1.0.0\", \"versionCode\": \"1\" } }";
    size_t name_len = strlen(cfg_name);
    size_t data_len = strlen(cfg_data);
    size_t off = 0;

    if (buf == NULL || size < 30 + name_len + data_len) {
        return 0;
    }

    /* 本地文件头签名 PK\x03\x04 */
    fhos_cli_put_u32(buf + off, 0x04034b50u);
    off += 4;
    fhos_cli_put_u16(buf + off, 20);          /* 版本 */
    off += 2;
    fhos_cli_put_u16(buf + off, 0);           /* 通用标志 */
    off += 2;
    fhos_cli_put_u16(buf + off, 0);           /* 压缩方式: stored */
    off += 2;
    fhos_cli_put_u16(buf + off, 0);           /* 修改时间 */
    off += 2;
    fhos_cli_put_u16(buf + off, 0);           /* 修改日期 */
    off += 2;
    fhos_cli_put_u32(buf + off, 0);           /* CRC32（骨架级不校验） */
    off += 4;
    fhos_cli_put_u32(buf + off, (uint32_t)data_len); /* 压缩后大小 */
    off += 4;
    fhos_cli_put_u32(buf + off, (uint32_t)data_len); /* 未压缩大小 */
    off += 4;
    fhos_cli_put_u16(buf + off, (uint16_t)name_len); /* 文件名长度 */
    off += 2;
    fhos_cli_put_u16(buf + off, 0);           /* 扩展字段长度 */
    off += 2;
    memcpy(buf + off, cfg_name, name_len);
    off += name_len;
    memcpy(buf + off, cfg_data, data_len);
    off += data_len;

    return off;
}

static void fhos_cli_check_harmony(FhosDoctorReport *report)
{
    uint8_t buf[0x200];
    size_t buf_len;
    FhosHarmonyResult rc;
    FhosHapInfo info;

    buf_len = fhos_cli_hap_zip_write(buf, sizeof(buf));
    if (buf_len == 0) {
        fhos_cli_add_item(report, "harmony", FHOS_CHECK_FAIL,
                          "无法合成最小 HAP 冒烟数据");
        return;
    }

    memset(&info, 0, sizeof(info));
    rc = fhos_hap_parse((const unsigned char *)buf, buf_len, &info);
    if (rc != FHOS_HARMONY_OK) {
        fhos_cli_add_item(report, "harmony", FHOS_CHECK_FAIL,
                          "最小 stored 条目 ZIP 解析失败");
        return;
    }

    if (info.package_name == NULL ||
        info.config_offset == 0) {
        fhos_hap_info_free(&info);
        fhos_cli_add_item(report, "harmony", FHOS_CHECK_FAIL,
                          "HAP 解析字段不符合预期");
        return;
    }

    fhos_hap_info_free(&info);
    fhos_cli_add_item(report, "harmony", FHOS_CHECK_PASS,
                      "最小 stored 条目 HAP 解析冒烟通过");
}

/* ------------------------------------------------------------------ */
/* fhos_cli_doctor：全组件自检                                          */
/* ------------------------------------------------------------------ */

FhosCliResult fhos_cli_doctor(FhosDoctorReport *report)
{
    if (report == NULL) {
        return FHOS_CLI_ERR_INVALID_ARG;
    }

    memset(report, 0, sizeof(*report));

    fhos_cli_check_kernel(report);
    fhos_cli_check_pkg_dep(report);
    fhos_cli_check_desktop(report);
    fhos_cli_check_win_pe(report);
    fhos_cli_check_harmony(report);

    if (report->fail_count > 0) {
        return FHOS_CLI_ERR_CHECK_FAILED;
    }
    return FHOS_CLI_OK;
}

/* ------------------------------------------------------------------ */
/* 子命令：version / doctor / help                                      */
/* ------------------------------------------------------------------ */

static void fhos_cli_print_usage(void)
{
    printf("用法: fhos <子命令>\n");
    printf("  version  打印 fhos 版本与五大组件版本号\n");
    printf("  doctor   执行全组件自检并输出自检报告\n");
    printf("  help     显示本帮助说明\n");
}

static void fhos_cli_cmd_version(void)
{
    printf("fhos %s\n", FHOS_CLI_VERSION);
    printf("  fhos-pkg    %s\n", FHOS_PKG_VERSION);
    printf("  fhos-win    %s\n", FHOS_WIN_VERSION);
    printf("  fhos-harmony %s\n", FHOS_HARMONY_VERSION);
    printf("  fhos-desktop %s\n", FHOS_DESKTOP_VERSION);
    printf("  fhos-kernel  %s\n", FHOS_KERNEL_VERSION);
}

static FhosCliResult fhos_cli_cmd_doctor(void)
{
    FhosDoctorReport report;
    FhosCliResult rc;
    size_t i;

    rc = fhos_cli_doctor(&report);

    for (i = 0; i < report.item_count; i++) {
        printf("[%s] %-8s %s\n",
               fhos_cli_check_status_str(report.items[i].status),
               report.items[i].name,
               report.items[i].detail);
    }

    printf("汇总: 共 %zu 项, 通过 %zu, 失败 %zu, 跳过 %zu\n",
           report.item_count, report.pass_count,
           report.fail_count, report.skip_count);

    return rc;
}

FhosCliResult fhos_cli_run(int argc, char **argv, int *out_exit_code)
{
    const char *subcmd = NULL;
    FhosCliResult rc = FHOS_CLI_OK;
    int exit_code = 0;

    if (argc > 1 && argv != NULL && argv[1] != NULL) {
        subcmd = argv[1];
    }

    if (subcmd == NULL || strcmp(subcmd, "help") == 0) {
        fhos_cli_print_usage();
        exit_code = 0;
    } else if (strcmp(subcmd, "version") == 0) {
        fhos_cli_cmd_version();
        exit_code = 0;
    } else if (strcmp(subcmd, "doctor") == 0) {
        rc = fhos_cli_cmd_doctor();
        /* 自检存在 FAIL 时退出码置 1 */
        exit_code = (rc == FHOS_CLI_ERR_CHECK_FAILED) ? 1 : 0;
    } else {
        printf("未知子命令: %s\n", subcmd);
        fhos_cli_print_usage();
        exit_code = 2;
        rc = FHOS_CLI_ERR_INVALID_ARG;
    }

    if (out_exit_code != NULL) {
        *out_exit_code = exit_code;
    }
    return rc;
}
