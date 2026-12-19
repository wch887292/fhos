/*
 * fhos-cli.h - fhos 统一集成入口公共头文件
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本头文件定义 fhos 统一集成入口（fhos-cli）的公共 API、错误码枚举
 * FhosCliResult、自检项结构 FhosCheckItem、自检报告结构
 * FhosDoctorReport 与自检状态枚举 FhosCheckStatus，并声明自检执行
 * fhos_cli_doctor、命令行入口 fhos_cli_run、错误码与自检状态字符串
 * 转换等函数。
 *
 * 骨架级说明：本组件为纯 C99 实现，仅依赖 C 标准库，不依赖任何第三方
 * 库，可在 Windows MinGW gcc 下以 -std=c99 -Wall -Wextra 零告警编译。
 * fhos-cli 把 fhos-kernel、fhos-pkg、fhos-desktop、fhos-win、
 * fhos-harmony 五大组件串成一个可演示的 fhos 主命令。
 */

#ifndef FHOS_CLI_H
#define FHOS_CLI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-cli 版本号 */
#define FHOS_CLI_VERSION "0.1.0"

/*
 * FhosCliResult - fhos 统一集成入口统一错误码
 *
 * 所有公共函数均返回 FhosCliResult，FHOS_CLI_OK 表示成功，
 * 其余值表示各类错误，便于上层区分失败原因。风格对齐
 * src/fhos-kernel/fhos-kernel.h 的 FhosKernelResult 枚举。
 */
typedef enum FhosCliResult {
    FHOS_CLI_OK = 0,                /* 成功 */
    FHOS_CLI_ERR_INVALID_ARG,       /* 参数非法（空指针等） */
    FHOS_CLI_ERR_NO_MEMORY,         /* 内存分配失败 */
    FHOS_CLI_ERR_LIMIT,             /* 资源数量已达容量上限 */
    FHOS_CLI_ERR_NOT_FOUND,         /* 目标条目不存在 */
    FHOS_CLI_ERR_INTERNAL,          /* 内部未知错误 */
    FHOS_CLI_ERR_CHECK_FAILED       /* 自检存在失败项 */
} FhosCliResult;

/*
 * FhosCheckStatus - 自检项判定状态
 */
typedef enum FhosCheckStatus {
    FHOS_CHECK_PASS, /* 通过 */
    FHOS_CHECK_FAIL, /* 失败 */
    FHOS_CHECK_SKIP  /* 跳过（当前环境无法执行） */
} FhosCheckStatus;

/*
 * FhosCheckItem - 单条自检项
 *
 * name   : 自检项英文短名（如 kernel、pkg-dep）
 * status : 判定状态（PASS / FAIL / SKIP）
 * detail : 一句话中文说明
 */
typedef struct FhosCheckItem {
    char name[64];
    FhosCheckStatus status;
    char detail[128];
} FhosCheckItem;

/*
 * FhosDoctorReport - fhos doctor 自检报告
 *
 * items     : 自检项数组，容量 8
 * item_count: 已记录的自检项数量
 * pass_count: 通过项数量
 * fail_count: 失败项数量
 * skip_count: 跳过项数量
 */
typedef struct FhosDoctorReport {
    FhosCheckItem items[8];
    size_t item_count;
    size_t pass_count;
    size_t fail_count;
    size_t skip_count;
} FhosDoctorReport;

/*
 * fhos_cli_doctor - 执行 fhos 全组件自检
 *
 * 依次执行 kernel、pkg-dep、desktop、win-pe、harmony 五项自检，
 * 每项结果写入 report->items，并统计 pass/fail/skip 数量。
 * report 为 NULL 时返回 FHOS_CLI_ERR_INVALID_ARG。
 *
 * 返回值：全部 PASS 或含 SKIP 无 FAIL 时返回 FHOS_CLI_OK，
 * 存在任何 FAIL 时返回 FHOS_CLI_ERR_CHECK_FAILED。
 */
FhosCliResult fhos_cli_doctor(FhosDoctorReport *report);

/*
 * fhos_cli_run - fhos 主命令入口
 *
 * 解析 argv 中的子命令并执行：
 *   version - 打印 fhos 版本与五大组件版本号
 *   doctor  - 执行自检并逐项打印，退出码 0 表示无 FAIL、1 表示有 FAIL
 *   help 或无参数 - 打印用法说明
 *   未知子命令 - 打印错误与用法，out_exit_code 置 2
 *
 * out_exit_code 为 NULL 时忽略；本函数内部不得调用 exit。
 */
FhosCliResult fhos_cli_run(int argc, char **argv, int *out_exit_code);

/*
 * fhos_cli_result_str - 将错误码转换为可读字符串
 */
const char *fhos_cli_result_str(FhosCliResult r);

/*
 * fhos_cli_check_status_str - 将自检状态转换为可读字符串
 */
const char *fhos_cli_check_status_str(FhosCheckStatus s);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_CLI_H */
