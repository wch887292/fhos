/*
 * fhos-harmony.h - 鸿蒙 OpenHarmony 应用（HAP）解析与 ArkUI 桥接公共头
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 组件定位：
 *   fhos 兼容鸿蒙 OpenHarmony 应用（HAP 包 = ZIP 容器，内含 config.json
 *   与 HAP 字节码）。本组件为骨架级 HAP 解析 + ArkUI 桥接占位，提供：
 *     - HAP 文件格式解析（ZIP 签名校验、config.json 条目定位）
 *     - FhosHapInfo 元数据填充（包名、版本、ability 列表、模块数）
 *     - ArkUI 桥接占位接口（后续阶段实现）
 *
 * 目标平台：Debian 12 / Linux x86_64（本机仅作者化，不要求本机可编译）。
 * 语言标准：C99，仅 C 标准库，不依赖第三方库。
 */

#ifndef FHOS_HARMONY_H
#define FHOS_HARMONY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-harmony 组件版本号 */
#define FHOS_HARMONY_VERSION "0.1.0"

/* FhosHarmonyResult - HAP 解析与桥接操作结果码 */
typedef enum FhosHarmonyResult {
    FHOS_HARMONY_OK = 0,            /* 成功 */
    FHOS_HARMONY_ERR_INVALID_ARG,   /* 参数非法（空指针、长度为零等） */
    FHOS_HARMONY_ERR_NOT_FOUND,     /* 未找到 config.json 条目 */
    FHOS_HARMONY_ERR_BAD_HAP,       /* HAP 文件格式非法（无 ZIP 签名等） */
    FHOS_HARMONY_ERR_NO_MEMORY,     /* 内存分配失败 */
    FHOS_HARMONY_ERR_UNSUPPORTED,   /* 暂不支持的 HAP 特性 */
    FHOS_HARMONY_ERR_INTERNAL       /* 内部错误 */
} FhosHarmonyResult;

/* FhosHapAbility - HAP 内一个 ability 的元信息 */
typedef struct FhosHapAbility {
    char *name;         /* ability 名称 */
    char *type;         /* ability 类型（page/service 等），可为 NULL */
} FhosHapAbility;

/* FhosHapInfo - HAP 包解析结果 */
typedef struct FhosHapInfo {
    char *package_name;         /* 包名（bundleName） */
    char *version_name;         /* 版本名（如 1.0.0） */
    char *version_code;         /* 版本号（字符串形式） */
    FhosHapAbility *abilities;  /* ability 列表 */
    size_t ability_count;       /* ability 数量 */
    size_t module_count;        /* 模块数 */
    size_t config_offset;       /* config.json 条目在 HAP 中的偏移 */
    size_t config_length;       /* config.json 条目长度 */
} FhosHapInfo;

/*
 * fhos_hap_parse - 解析 HAP 文件字节流
 *
 * 输入：
 *   data     - HAP 文件完整字节流
 *   data_len - 字节流长度
 *   out      - 输出 FhosHapInfo，由调用者负责用 fhos_hap_info_free 释放
 *
 * 行为（骨架级）：
 *   1. 校验 ZIP 签名（PK\x03\x04 魔数在节区内出现）
 *   2. 定位第一个 config.json 条目位置（仅偏移与长度，不做 zip 解压）
 *   3. 填充 FhosHapInfo 的包名、版本、ability 列表、模块数
 *
 * 返回：FHOS_HARMONY_OK 或对应错误码。
 */
FhosHarmonyResult fhos_hap_parse(const unsigned char *data,
                                 size_t data_len,
                                 FhosHapInfo *out);

/*
 * fhos_hap_extract_config - 从 HAP 中解压提取 config.json 原文
 *
 * 输入：
 *   data     - HAP 文件完整字节流
 *   data_len - 字节流长度
 *   out_json - 调用者提供的输出缓冲，成功后写入以 NUL 结尾的 config.json 文本
 *   out_cap  - out_json 容量（字节）
 *   out_len  - 可选，回写实际写入字节数（不含结尾 NUL），可为 NULL
 *
 * 行为：
 *   1. 逆序扫描 ZIP 中央目录结束记录 EOCD（PK\x05\x06）
 *   2. 遍历中央目录条目，找到名为 config.json 的条目（兼容子目录前缀）
 *   3. stored（方式 0）直接拷贝；deflate（方式 8）在 FHOS_ENABLE_ZLIB
 *      编译期启用时用 zlib uncompress 解压，否则返回 FHOS_HARMONY_ERR_UNSUPPORTED
 *   4. 输出以 NUL 结尾（容量足够时）
 *
 * 返回：FHOS_HARMONY_OK 或对应错误码。FhosHapInfo 与 fhos_hap_parse 接口不变。
 */
FhosHarmonyResult fhos_hap_extract_config(const unsigned char *data,
                                          size_t data_len,
                                          char *out_json,
                                          size_t out_cap,
                                          size_t *out_len);

/*
 * fhos_hap_info_free - 释放 fhos_hap_parse 填充的 FhosHapInfo
 */
void fhos_hap_info_free(FhosHapInfo *info);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_HARMONY_H */