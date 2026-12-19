/*
 * fhos-pkg.h - fhos-pkg 包管理器公共头文件
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 本头文件定义 fhos-pkg 的公共 API、错误码枚举 FhosPkgResult
 * 以及依赖图结构 FhosDepGraph 与依赖解析函数 fhos_dep_resolve。
 * 目标平台：Debian 12 (bookworm) / Linux x86_64，C99。
 */

#ifndef FHOS_PKG_H
#define FHOS_PKG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* fhos-pkg 版本号 */
#define FHOS_PKG_VERSION "0.1.0"

/*
 * FhosPkgResult - fhos-pkg 统一错误码
 *
 * 所有公共函数均返回 FhosPkgResult，FHOS_PKG_OK 表示成功，
 * 其余值表示各类错误，便于上层区分失败原因。
 */
typedef enum FhosPkgResult {
    FHOS_PKG_OK = 0,              /* 成功 */
    FHOS_PKG_ERR_INVALID_ARG,     /* 参数非法（空指针、空包名等） */
    FHOS_PKG_ERR_NOT_FOUND,       /* 包不存在 */
    FHOS_PKG_ERR_ALREADY_EXISTS,  /* 包已存在 */
    FHOS_PKG_ERR_DEP_CYCLE,       /* 依赖关系存在环 */
    FHOS_PKG_ERR_DEP_MISSING,     /* 依赖缺失 */
    FHOS_PKG_ERR_IO,              /* 文件/仓库读写失败 */
    FHOS_PKG_ERR_NETWORK,         /* 网络/仓库同步失败 */
    FHOS_PKG_ERR_NO_MEMORY,       /* 内存分配失败 */
    FHOS_PKG_ERR_UNSUPPORTED,     /* 不支持的子命令或特性 */
    FHOS_PKG_ERR_INTERNAL         /* 内部未知错误 */
} FhosPkgResult;

/*
 * FhosPkgPackage - 软件包描述
 *
 * name     : 包名（唯一标识）
 * version  : 版本字符串，如 "1.2.3"
 * deps     : 依赖包名数组
 * dep_count: deps 数组长度
 */
typedef struct FhosPkgPackage {
    const char *name;
    const char *version;
    const char **deps;
    size_t dep_count;
} FhosPkgPackage;

/*
 * FhosDepGraph - 依赖图
 *
 * packages    : 参与解析的软件包数组
 * package_count: 软件包数量
 * order       : 解析成功后得到的拓扑排序结果（包名字符串数组），
 *               由 fhos_dep_resolve 内部分配，调用方用 fhos_dep_graph_free 释放
 * order_count : order 中元素个数
 */
typedef struct FhosDepGraph {
    const FhosPkgPackage *packages;
    size_t package_count;
    char **order;
    size_t order_count;
} FhosDepGraph;

/*
 * fhos_dep_resolve - 依赖解析（拓扑排序 + 循环依赖检测）
 *
 * 对 graph->packages 中的全部包做依赖解析：
 * 1. 若存在循环依赖，返回 FHOS_PKG_ERR_DEP_CYCLE，order 保持为空；
 * 2. 若某包依赖的包不在 packages 中，返回 FHOS_PKG_ERR_DEP_MISSING；
 * 3. 成功时按依赖优先顺序填充 graph->order（被依赖者在前），
 *    返回 FHOS_PKG_OK。
 *
 * 调用方负责在解析前将 graph->order 置为 NULL、order_count 置为 0，
 * 并在使用完毕后调用 fhos_dep_graph_free 释放内部资源。
 */
FhosPkgResult fhos_dep_resolve(FhosDepGraph *graph);

/*
 * fhos_dep_graph_free - 释放 fhos_dep_resolve 分配的内部资源
 */
void fhos_dep_graph_free(FhosDepGraph *graph);

/*
 * fhos_pkg_install - 安装软件包（含依赖解析）
 * 返回 FHOS_PKG_OK 或相应错误码。
 */
FhosPkgResult fhos_pkg_install(const char *name);

/*
 * fhos_pkg_remove - 卸载软件包
 * 返回 FHOS_PKG_OK 或相应错误码。
 */
FhosPkgResult fhos_pkg_remove(const char *name);

/*
 * fhos_pkg_list - 列出已安装软件包
 * 返回 FHOS_PKG_OK 或相应错误码。
 */
FhosPkgResult fhos_pkg_list(void);

/*
 * fhos_pkg_update - 更新软件仓库索引
 * 返回 FHOS_PKG_OK 或相应错误码。
 */
FhosPkgResult fhos_pkg_update(void);

/*
 * fhos_pkg_search - 在仓库中搜索软件包
 * 返回 FHOS_PKG_OK 或相应错误码。
 */
FhosPkgResult fhos_pkg_search(const char *keyword);

#ifdef __cplusplus
}
#endif

#endif /* FHOS_PKG_H */