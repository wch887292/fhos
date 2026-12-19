/*
 * fhos-win.h - fhos-win Windows 应用兼容层公共头文件
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本头文件定义 fhos-win 的公共 API、错误码枚举 FhosWinResult、
 * PE 镜像结构 FhosPeImage，以及 fhos_win_run / fhos_win_load_pe /
 * fhos_pe_parse 三个核心函数声明。
 * 目标平台：Debian 12 (bookworm) / Linux x86_64，C99。
 */

#ifndef FHOS_WIN_H
#define FHOS_WIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-win 版本号 */
#define FHOS_WIN_VERSION "0.1.0"

/*
 * FhosWinResult - fhos-win 统一错误码
 *
 * 所有公共函数均返回 FhosWinResult，FHOS_WIN_OK 表示成功，
 * 其余值表示各类错误，便于上层区分失败原因。
 */
typedef enum FhosWinResult {
    FHOS_WIN_OK = 0,              /* 成功 */
    FHOS_WIN_ERR_INVALID_ARG,     /* 参数非法（空指针、空路径等） */
    FHOS_WIN_ERR_NOT_FOUND,       /* 文件不存在 */
    FHOS_WIN_ERR_IO,              /* 文件读写失败 */
    FHOS_WIN_ERR_NO_MEMORY,       /* 内存分配失败 */
    FHOS_WIN_ERR_BAD_PE,          /* PE 文件格式非法（签名/头部/节表损坏） */
    FHOS_WIN_ERR_UNSUPPORTED,     /* 不支持的机器类型或特性 */
    FHOS_WIN_ERR_WINE_NOT_FOUND,   /* 未安装 Wine，无法桥接运行 */
    FHOS_WIN_ERR_EXEC,            /* fork/exec 启动 Wine 失败 */
    FHOS_WIN_ERR_INTERNAL         /* 内部未知错误 */
} FhosWinResult;

/*
 * FhosPeSection - PE 节表项（骨架级）
 *
 * name            : 节名称（8 字节，不足 8 字节以 NUL 结尾）
 * virtual_size    : 内存中节的大小
 * virtual_address : 内存中节的 RVA（相对虚拟地址）
 * raw_size        : 文件中节数据的大小
 * raw_offset      : 节数据在文件中的偏移
 * characteristics : 节属性标志
 */
typedef struct FhosPeSection {
    char name[9];
    uint32_t virtual_size;
    uint32_t virtual_address;
    uint32_t raw_size;
    uint32_t raw_offset;
    uint32_t characteristics;
} FhosPeSection;

/*
 * FhosPeImage - 解析后的 PE 镜像描述
 *
 * machine          : 机器类型（如 0x014c = IMAGE_FILE_MACHINE_I386，
 *                     0x8664 = IMAGE_FILE_MACHINE_AMD64）
 * section_count    : 节表项数量
 * entry_point      : 入口点 RVA（AddressOfEntryPoint）
 * image_base        : 镜像基址（可选字段，骨架级可置 0）
 * sections         : 节表数组，由 fhos_pe_parse 内部分配，
 *                     调用方用 fhos_pe_image_free 释放
 */
typedef struct FhosPeImage {
    uint16_t machine;
    uint16_t section_count;
    uint32_t entry_point;
    uint64_t image_base;
    FhosPeSection *sections;
} FhosPeImage;

/*
 * fhos_pe_parse - 解析内存中的 PE 字节流
 *
 * 对 data 指向的 size 字节 PE 镜像做边界校验并解析：
 *   1. 校验 MZ 签名（'MZ'）与 e_lfanew 偏移；
 *   2. 校验 PE 签名（"PE\0\0"）；
 *   3. 解析 IMAGE_FILE_HEADER（机器类型、节数量、可选头大小）；
 *   4. 解析可选头中的入口点与镜像基址；
 *   5. 解析节表并填充 image->sections。
 *
 * 成功时返回 FHOS_WIN_OK，image->sections 由本函数分配，
 * 调用方使用完毕后必须调用 fhos_pe_image_free 释放。
 * 任何越界或签名不匹配均返回 FHOS_WIN_ERR_BAD_PE。
 */
FhosWinResult fhos_pe_parse(const uint8_t *data, size_t size,
                           FhosPeImage *image);

/*
 * fhos_pe_image_free - 释放 fhos_pe_parse 分配的节表数组
 */
void fhos_pe_image_free(FhosPeImage *image);

/*
 * fhos_win_load_pe - 从磁盘读取 PE 文件并解析
 *
 * 读取 path 指向的 Windows 可执行文件，调用 fhos_pe_parse 解析，
 * 成功时返回 FHOS_WIN_OK 并填充 image。
 */
FhosWinResult fhos_win_load_pe(const char *path, FhosPeImage *image);

/*
 * fhos_win_run - 通过 Wine 桥接运行 Windows 可执行文件
 *
 * 在子进程中 fork/exec 调用 wine <path>。若系统未安装 Wine，
 * 打印提示并以 FHOS_WIN_ERR_WINE_NOT_FOUND 返回。
 * 成功启动时返回 FHOS_WIN_OK（不等待程序退出）。
 */
FhosWinResult fhos_win_run(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_WIN_H */