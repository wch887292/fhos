/*
 * main.c - fhos 主命令可执行文件入口
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本文件仅作为 fhos 可执行文件的入口，调用统一集成入口
 * fhos_cli_run 解析并执行子命令，并把退出码原样返回给操作系统。
 *
 * 链接约束：本可执行文件只链入 fhos-cli.c 与五个无 main 的组件实现
 * （fhos-dep.c、fhos-pe.c、fhos-hap.c、fhos-desktop.c、
 * fhos-kernel.c），不链 fhos-pkg.c 与 fhos-win.c。
 */

#include "fhos-cli.h"

#include <stdio.h>

int main(int argc, char **argv)
{
    int exit_code = 0;

    (void)fhos_cli_run(argc, argv, &exit_code);
    return exit_code;
}
