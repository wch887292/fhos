/*
 * test-cli.c - fhos-cli 统一集成入口单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 覆盖 fhos-cli 的核心路径：全组件自检报告内容、自检状态字符串转换、
 * 命令行入口的退出码约定。全部断言通过返回 0，任一失败返回 1。
 */

#include "../fhos-cli.h"

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond, msg)                                       \
    do {                                                        \
        if (cond) {                                             \
            printf("PASS: %s\n", (msg));                        \
        } else {                                                \
            printf("FAIL: %s\n", (msg));                        \
            g_failures++;                                       \
        }                                                       \
    } while (0)

/* 在报告中按 name 查找自检项，找到返回下标，否则返回 -1 */
static int fhos_cli_test_find_item(const FhosDoctorReport *report,
                                   const char *name)
{
    size_t i;

    for (i = 0; i < report->item_count; i++) {
        if (strcmp(report->items[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int main(void)
{
    FhosDoctorReport report;
    FhosCliResult rc;
    int idx;
    int exit_code = -1;
    char *argv_help[] = { "fhos", "help", NULL };
    char *argv_bad[] = { "fhos", "nope", NULL };

    /* 1. doctor 传入合法 report，返回 OK 且无 FAIL */
    rc = fhos_cli_doctor(&report);
    CHECK(rc == FHOS_CLI_OK, "fhos_cli_doctor 返回 OK");
    CHECK(report.fail_count == 0, "自检报告无失败项");

    /* 2. 报告自检项数量为 5 */
    CHECK(report.item_count == 5, "自检项数量为 5");

    /* 3. kernel 项状态为 PASS */
    idx = fhos_cli_test_find_item(&report, "kernel");
    CHECK(idx >= 0 && report.items[idx].status == FHOS_CHECK_PASS,
          "kernel 自检项为 PASS");

    /* 4. pkg-dep 项状态为 PASS */
    idx = fhos_cli_test_find_item(&report, "pkg-dep");
    CHECK(idx >= 0 && report.items[idx].status == FHOS_CHECK_PASS,
          "pkg-dep 自检项为 PASS");

    /* 5. desktop 项状态为 PASS */
    idx = fhos_cli_test_find_item(&report, "desktop");
    CHECK(idx >= 0 && report.items[idx].status == FHOS_CHECK_PASS,
          "desktop 自检项为 PASS");

    /* 6. 自检状态字符串非 NULL 且互不相同 */
    {
        const char *s_pass = fhos_cli_check_status_str(FHOS_CHECK_PASS);
        const char *s_fail = fhos_cli_check_status_str(FHOS_CHECK_FAIL);
        const char *s_skip = fhos_cli_check_status_str(FHOS_CHECK_SKIP);

        CHECK(s_pass != NULL && s_fail != NULL && s_skip != NULL,
              "自检状态字符串均非 NULL");
        CHECK(strcmp(s_pass, s_fail) != 0 &&
              strcmp(s_pass, s_skip) != 0 &&
              strcmp(s_fail, s_skip) != 0,
              "自检状态字符串互不相同");
    }

    /* 7. 命令行入口退出码约定 */
    exit_code = -1;
    (void)fhos_cli_run(2, argv_bad, &exit_code);
    CHECK(exit_code == 2, "未知子命令退出码为 2");

    exit_code = -1;
    (void)fhos_cli_run(2, argv_help, &exit_code);
    CHECK(exit_code == 0, "help 子命令退出码为 0");

    if (g_failures > 0) {
        printf("\n%d 项断言失败\n", g_failures);
        return 1;
    }
    printf("\n全部断言通过\n");
    return 0;
}
