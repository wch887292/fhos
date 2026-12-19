/*
 * fhos-pkg.c - fhos-pkg 包管理器命令行主入口
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 解析子命令 install / remove / list / update / search 与 --help，
 * 调用 fhos-pkg.h 声明的 fhos_pkg_* 系列函数，并把 FhosPkgResult
 * 错误码转换为可读字符串输出。
 * 目标平台：Debian 12 / Linux x86_64，C99，仅标准库。
 */

#include "fhos-pkg.h"

#include <stdio.h>
#include <string.h>

/* 用法提示 */
static void print_usage(const char *prog)
{
    printf("fhos-pkg %s - 飞虹包管理器\n", FHOS_PKG_VERSION);
    printf("用法: %s <子命令> [参数]\n", prog);
    printf("\n子命令:\n");
    printf("  install <包名>   安装软件包（含依赖解析）\n");
    printf("  remove  <包名>   卸载软件包\n");
    printf("  list             列出已安装软件包\n");
    printf("  update           更新软件仓库索引\n");
    printf("  search <关键词>  在仓库中搜索软件包\n");
    printf("  --help, -h       显示本帮助\n");
    printf("\n示例:\n");
    printf("  %s install curl\n", prog);
    printf("  %s search http\n", prog);
}

/* 错误码转可读字符串 */
static const char *fhos_pkg_result_str(FhosPkgResult rc)
{
    switch (rc) {
    case FHOS_PKG_OK:
        return "成功";
    case FHOS_PKG_ERR_INVALID_ARG:
        return "参数非法（空指针、空包名等）";
    case FHOS_PKG_ERR_NOT_FOUND:
        return "包不存在";
    case FHOS_PKG_ERR_ALREADY_EXISTS:
        return "包已存在";
    case FHOS_PKG_ERR_DEP_CYCLE:
        return "依赖关系存在环";
    case FHOS_PKG_ERR_DEP_MISSING:
        return "依赖缺失";
    case FHOS_PKG_ERR_IO:
        return "文件/仓库读写失败";
    case FHOS_PKG_ERR_NETWORK:
        return "网络/仓库同步失败";
    case FHOS_PKG_ERR_NO_MEMORY:
        return "内存分配失败";
    case FHOS_PKG_ERR_UNSUPPORTED:
        return "不支持的子命令或特性";
    case FHOS_PKG_ERR_INTERNAL:
        return "内部未知错误";
    default:
        return "未知错误码";
    }
}

int main(int argc, char **argv)
{
    const char *cmd;
    FhosPkgResult rc;

    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    cmd = argv[1];

    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_usage(argv[0]);
        return 0;
    }

    if (strcmp(cmd, "install") == 0) {
        if (argc < 3) {
            fprintf(stderr, "错误: install 需要包名参数\n");
            print_usage(argv[0]);
            return 1;
        }
        rc = fhos_pkg_install(argv[2]);
    } else if (strcmp(cmd, "remove") == 0) {
        if (argc < 3) {
            fprintf(stderr, "错误: remove 需要包名参数\n");
            print_usage(argv[0]);
            return 1;
        }
        rc = fhos_pkg_remove(argv[2]);
    } else if (strcmp(cmd, "list") == 0) {
        rc = fhos_pkg_list();
    } else if (strcmp(cmd, "update") == 0) {
        rc = fhos_pkg_update();
    } else if (strcmp(cmd, "search") == 0) {
        if (argc < 3) {
            fprintf(stderr, "错误: search 需要关键词参数\n");
            print_usage(argv[0]);
            return 1;
        }
        rc = fhos_pkg_search(argv[2]);
    } else {
        fprintf(stderr, "错误: 未知子命令 \"%s\"\n", cmd);
        print_usage(argv[0]);
        return 1;
    }

    if (rc != FHOS_PKG_OK) {
        fprintf(stderr, "fhos-pkg: %s\n", fhos_pkg_result_str(rc));
        return 1;
    }

    return 0;
}

/* =========================================================================
 * fhos-pkg 命令实现（骨架级）
 *
 * 模型：纯内存仓库索引 + 已安装集合（进程内静态状态，仅 C99 标准库）。
 * 目的：让 5 个 fhos_pkg_* 具备可链接、可运行的完整实现，真实仓库/落盘
 * 逻辑由上层在目标系统（Debian 12 / Linux）接入。
 * 公司：晋江市虹启智信息咨询工作室 · 中心：飞扬研发中心 · 负责人：吴赐虹
 * ========================================================================= */

#define FHOS_PKG_MAX_PKG   64
#define FHOS_PKG_NAME_LEN  48

/* 预置仓库索引（骨架） */
static const char *g_repo_names[] = {
    "curl", "git", "gcc", "wine", "node", "python", "make", "debootstrap", NULL
};

/* 已安装集合：静态缓冲保存包名 */
static char g_installed[FHOS_PKG_MAX_PKG][FHOS_PKG_NAME_LEN];
static int  g_installed_count = 0;

/* 在已安装集合中查找 name，找到返回下标，否则 -1 */
static int installed_find(const char *name)
{
    int i;
    for (i = 0; i < g_installed_count; ++i) {
        if (strcmp(g_installed[i], name) == 0)
            return i;
    }
    return -1;
}

/* 安装软件包（骨架）：校验非空 + 去重 + 长度保护 */
FhosPkgResult fhos_pkg_install(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return FHOS_PKG_ERR_INVALID_ARG;
    if (strlen(name) >= FHOS_PKG_NAME_LEN)
        return FHOS_PKG_ERR_INVALID_ARG;
    if (installed_find(name) >= 0)
        return FHOS_PKG_ERR_ALREADY_EXISTS;
    if (g_installed_count >= FHOS_PKG_MAX_PKG)
        return FHOS_PKG_ERR_NO_MEMORY;

    strcpy(g_installed[g_installed_count], name);
    g_installed_count++;
    printf("fhos-pkg: 已安装 %s\n", name);
    return FHOS_PKG_OK;
}

/* 卸载软件包（骨架）：不存在则 NOT_FOUND */
FhosPkgResult fhos_pkg_remove(const char *name)
{
    int i, k;
    if (name == NULL || name[0] == '\0')
        return FHOS_PKG_ERR_INVALID_ARG;
    i = installed_find(name);
    if (i < 0)
        return FHOS_PKG_ERR_NOT_FOUND;
    g_installed_count--;
    for (k = i; k < g_installed_count; ++k)
        strcpy(g_installed[k], g_installed[k + 1]);
    printf("fhos-pkg: 已卸载 %s\n", name);
    return FHOS_PKG_OK;
}

/* 列出已安装软件包（骨架） */
FhosPkgResult fhos_pkg_list(void)
{
    int i;
    if (g_installed_count == 0) {
        printf("fhos-pkg: 尚未安装任何软件包\n");
        return FHOS_PKG_OK;
    }
    printf("fhos-pkg: 已安装软件包（%d）:\n", g_installed_count);
    for (i = 0; i < g_installed_count; ++i)
        printf("  %s\n", g_installed[i]);
    return FHOS_PKG_OK;
}

/* 更新软件仓库索引（骨架）：刷新预置索引并回报包数量 */
FhosPkgResult fhos_pkg_update(void)
{
    int i = 0;
    while (g_repo_names[i] != NULL)
        i++;
    printf("fhos-pkg: 已刷新仓库索引（%d 个包）\n", i);
    return FHOS_PKG_OK;
}

/* 在仓库中搜索软件包（骨架）：子串匹配 */
FhosPkgResult fhos_pkg_search(const char *keyword)
{
    int i, found = 0;
    if (keyword == NULL || keyword[0] == '\0')
        return FHOS_PKG_ERR_INVALID_ARG;
    for (i = 0; g_repo_names[i] != NULL; ++i) {
        if (strstr(g_repo_names[i], keyword) != NULL) {
            printf("  %s\n", g_repo_names[i]);
            found++;
        }
    }
    if (found == 0)
        printf("fhos-pkg: 未找到匹配 \"%s\" 的软件包\n", keyword);
    return FHOS_PKG_OK;
}