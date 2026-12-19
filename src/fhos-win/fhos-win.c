/*
 * fhos-win.c - fhos-win Windows 应用兼容层命令行主入口
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 用法：
 *   fhos-win <windows-app.exe>   通过 Wine 桥接运行 Windows 可执行文件
 *   fhos-win --peinfo <file>     解析并打印 PE 头部信息（不依赖 Wine）
 *   fhos-win --help              显示帮助
 *
 * 目标平台：Debian 12 (bookworm) / Linux x86_64，C99，仅标准库。
 */

#include "fhos-win.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
/* Wine 桥接依赖 POSIX fork/exec/wait（目标系统 Linux）；
 * Windows/MinGW 下仅编译 CLI 骨架与 PE 解析，Wine 运行降级为提示。 */
#include <unistd.h>
#include <sys/wait.h>
#endif

/* 用法提示 */
static void print_usage(const char *prog)
{
    printf("fhos-win %s - 飞虹 Windows 应用兼容层（Wine 桥接）\n", FHOS_WIN_VERSION);
    printf("用法:\n");
    printf("  %s <windows-app.exe>   通过 Wine 运行 Windows 可执行文件\n", prog);
    printf("  %s --peinfo <file>     解析并打印 PE 头部信息（不依赖 Wine）\n", prog);
    printf("  %s --help, -h          显示本帮助\n", prog);
}

/* 错误码转可读字符串 */
static const char *fhos_win_result_str(FhosWinResult rc)
{
    switch (rc) {
    case FHOS_WIN_OK:
        return "成功";
    case FHOS_WIN_ERR_INVALID_ARG:
        return "参数非法（空指针、空路径等）";
    case FHOS_WIN_ERR_NOT_FOUND:
        return "文件不存在";
    case FHOS_WIN_ERR_IO:
        return "文件读写失败";
    case FHOS_WIN_ERR_NO_MEMORY:
        return "内存分配失败";
    case FHOS_WIN_ERR_BAD_PE:
        return "PE 文件格式非法（签名/头部/节表损坏）";
    case FHOS_WIN_ERR_UNSUPPORTED:
        return "不支持的机器类型或特性";
    case FHOS_WIN_ERR_WINE_NOT_FOUND:
        return "未安装 Wine，无法桥接运行";
    case FHOS_WIN_ERR_EXEC:
        return "fork/exec 启动 Wine 失败";
    case FHOS_WIN_ERR_INTERNAL:
        return "内部未知错误";
    default:
        return "未知错误码";
    }
}

/*
 * fhos_win_load_pe - 从磁盘读取 PE 文件并解析
 * 打开文件到内存后调用 fhos_pe_parse。目标平台 Linux；骨架级用 fopen/fread。
 */
FhosWinResult fhos_win_load_pe(const char *path, FhosPeImage *image)
{
    FILE *fp;
    long file_size;
    uint8_t *buf;

    if (path == NULL || path[0] == '\0' || image == NULL)
        return FHOS_WIN_ERR_INVALID_ARG;

    fp = fopen(path, "rb");
    if (fp == NULL)
        return FHOS_WIN_ERR_NOT_FOUND;

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return FHOS_WIN_ERR_IO;
    }
    file_size = ftell(fp);
    if (file_size < 0) {
        fclose(fp);
        return FHOS_WIN_ERR_IO;
    }
    rewind(fp);

    buf = (uint8_t *)malloc((size_t)file_size);
    if (buf == NULL) {
        fclose(fp);
        return FHOS_WIN_ERR_NO_MEMORY;
    }
    if (file_size > 0 &&
        fread(buf, 1, (size_t)file_size, fp) != (size_t)file_size) {
        free(buf);
        fclose(fp);
        return FHOS_WIN_ERR_IO;
    }
    fclose(fp);

    memset(image, 0, sizeof(*image));
    {
        FhosWinResult rc = fhos_pe_parse(buf, (size_t)file_size, image);
        free(buf);
        return rc;
    }
}

/*
 * fhos_win_run - 通过 Wine 桥接运行 Windows 可执行文件
 * fork/exec 调用 wine <path>；未安装 Wine 时返回 WINE_NOT_FOUND。
 * 成功启动即返回 OK（不等待子进程退出，交由上层管理生命周期）。
 */
FhosWinResult fhos_win_run(const char *path)
{
#ifndef _WIN32
    pid_t pid;

    if (path == NULL || path[0] == '\0')
        return FHOS_WIN_ERR_INVALID_ARG;

    pid = fork();
    if (pid == -1)
        return FHOS_WIN_ERR_EXEC;

    if (pid == 0) {
        /* 子进程：exec wine。若 wine 不存在，execv 失败后退出。 */
        char *args[3];
        args[0] = "wine";
        args[1] = (char *)path;
        args[2] = NULL;
        execvp(args[0], args);
        _exit(127); /* wine 未找到或 exec 失败 */
    }

    /* 父进程：短暂 waitpid 探测 wine 是否启动成功（仅用于错误码区分）。
     * 骨架级：若子进程以 127 立即退出，视为 WINE_NOT_FOUND。 */
    {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) == pid &&
            WIFEXITED(status) && WEXITSTATUS(status) == 127) {
            return FHOS_WIN_ERR_WINE_NOT_FOUND;
        }
    }
    return FHOS_WIN_OK;
#else
    /* Windows/MinGW：Wine 桥接不可用（fork/exec 为 POSIX），降级为明确提示。
     * 真实 Wine 运行在目标系统（Debian 12 / Linux）完成。 */
    if (path == NULL || path[0] == '\0')
        return FHOS_WIN_ERR_INVALID_ARG;
    fprintf(stderr, "fhos-win: 当前平台（Windows/MinGW）不支持 Wine 桥接运行，"
                    "请在目标系统（Debian 12 / Linux）编译运行。参数 \"%s\" 已校验。\n",
            path);
    return FHOS_WIN_ERR_UNSUPPORTED;
#endif
}

int main(int argc, char **argv)
{
    FhosWinResult rc;

    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_usage(argv[0]);
        return 0;
    }

    /* --peinfo <file>：解析并打印 PE 头部信息（不依赖 Wine） */
    if (strcmp(argv[1], "--peinfo") == 0) {
        FhosPeImage image;
        const char *path;
        if (argc < 3) {
            fprintf(stderr, "错误: --peinfo 需要文件路径参数\n");
            print_usage(argv[0]);
            return 1;
        }
        path = argv[2];
        memset(&image, 0, sizeof(image));
        rc = fhos_win_load_pe(path, &image);
        if (rc != FHOS_WIN_OK) {
            fprintf(stderr, "fhos-win: 解析失败: %s\n", fhos_win_result_str(rc));
            return 1;
        }
        printf("PE 解析成功: %s\n", path);
        printf("  机器类型   : 0x%04X\n", (unsigned)image.machine);
        printf("  节数       : %u\n", (unsigned)image.section_count);
        printf("  入口点 RVA : 0x%08X\n", (unsigned)image.entry_point);
        printf("  镜像基址   : 0x%llX\n",
               (unsigned long long)image.image_base);
        for (size_t i = 0; i < image.section_count; ++i) {
            printf("  节[%u] %-8s vsize=0x%X va=0x%X rawsize=0x%X rawoff=0x%X\n",
                   (unsigned)i,
                   image.sections[i].name,
                   (unsigned)image.sections[i].virtual_size,
                   (unsigned)image.sections[i].virtual_address,
                   (unsigned)image.sections[i].raw_size,
                   (unsigned)image.sections[i].raw_offset);
        }
        fhos_pe_image_free(&image);
        return 0;
    }

    /* 默认：运行 Windows 可执行文件（Wine 桥接） */
    rc = fhos_win_run(argv[1]);
    if (rc != FHOS_WIN_OK) {
        fprintf(stderr, "fhos-win: %s\n", fhos_win_result_str(rc));
        return 1;
    }
    return 0;
}
