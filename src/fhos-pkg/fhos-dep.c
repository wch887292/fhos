/*
 * fhos-dep.c - fhos-pkg 依赖解析实现
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 实现头文件声明的 fhos_dep_resolve 与 fhos_dep_graph_free。
 * 算法：Kahn 拓扑排序（入度计数）。
 *   - 建边方向：被依赖者(前置) -> 依赖者(后继)，indeg[i] = i 的前置未满足数。
 *     若 b 依赖 a，则 a -> b，indeg[b]++。拓扑序被依赖者在前（先装 a 再装 b）。
 *   - 依赖缺失（某包依赖的包名不在集合内）：FHOS_PKG_ERR_DEP_MISSING
 *   - 存在环：Kahn 流程结束后仍有节点未入序：FHOS_PKG_ERR_DEP_CYCLE
 *   - 成功：order 按被依赖者优先填充
 * 目标平台：Debian 12 / Linux x86_64，C99，仅标准库。
 */

#include "fhos-pkg.h"

#include <stdlib.h>
#include <string.h>

/* 内部查找：在 packages 集合中按名称定位索引，未找到返回 -1 */
static long find_pkg_index(const FhosDepGraph *graph, const char *name)
{
    size_t i;
    if (name == NULL)
        return -1;
    for (i = 0; i < graph->package_count; ++i) {
        if (graph->packages[i].name != NULL &&
            strcmp(graph->packages[i].name, name) == 0)
            return (long)i;
    }
    return -1;
}

/* 统一清理（释放所有已分配资源并复位 graph），失败路径共用，避免逐点重复 */
static void dep_resolve_cleanup(
    FhosDepGraph *graph, long *indeg, long **adj, long *adj_count,
    size_t *queue, size_t *order_buf, char **order_names)
{
    free(indeg);
    if (adj != NULL) {
        size_t i;
        for (i = 0; i < graph->package_count; ++i)
            free(adj[i]);
        free(adj);
    }
    free(adj_count);
    free(queue);
    free(order_buf);
    free(order_names);
    graph->order = NULL;
    graph->order_count = 0;
}

FhosPkgResult fhos_dep_resolve(FhosDepGraph *graph)
{
    size_t n, i, j, produced = 0;
    long *indeg = NULL;
    long **adj = NULL;
    long *adj_count = NULL;
    size_t *queue = NULL;
    size_t *order_buf = NULL;
    char **order_names = NULL;
    size_t head = 0, tail = 0;

    if (graph == NULL)
        return FHOS_PKG_ERR_INVALID_ARG;

    n = graph->package_count;
    if (n == 0) {
        graph->order = NULL;
        graph->order_count = 0;
        return FHOS_PKG_OK;
    }

    /* 入度数组 / 邻接表 / 计数 */
    indeg = (long *)calloc(n, sizeof(long));
    adj = (long **)calloc(n, sizeof(long *));
    adj_count = (long *)calloc(n, sizeof(long));
    if (indeg == NULL || adj == NULL || adj_count == NULL) {
        dep_resolve_cleanup(graph, indeg, adj, adj_count, NULL, NULL, NULL);
        return FHOS_PKG_ERR_NO_MEMORY;
    }

    /* 第一遍：校验依赖存在性 + 统计每个包的前置依赖数（= 需要满足的入度）
     * 若 b 依赖 a，则 a 是 b 的前置：indeg[b]++，边 a -> b。 */
    for (i = 0; i < n; ++i) {
        const FhosPkgPackage *p = &graph->packages[i];
        for (j = 0; j < p->dep_count; ++j) {
            long di = find_pkg_index(graph, p->deps[j]);
            if (di < 0) {
                /* 依赖缺失：某包依赖的包不在集合内 */
                dep_resolve_cleanup(graph, indeg, adj, adj_count, NULL, NULL, NULL);
                return FHOS_PKG_ERR_DEP_MISSING;
            }
            if (di != (long)i)
                indeg[i]++; /* 自依赖也计入，交由环检测判定 */
        }
    }

    /* 第二遍：分配后继表并填充（adj[u] = 依赖 u 的那些包，即 u 的后继）。
     * 若 b 依赖 a，则 a -> b：把 b 记进 a 的后继表。每个节点分配 n 容量
     * （后继数 ≤ n，骨架级足够），填充时按前置 di 挂到其后继表。 */
    for (i = 0; i < n; ++i) {
        adj[i] = (long *)malloc(n * sizeof(long));
        if (adj[i] == NULL) {
            dep_resolve_cleanup(graph, indeg, adj, adj_count, NULL, NULL, NULL);
            return FHOS_PKG_ERR_NO_MEMORY;
        }
    }
    for (i = 0; i < n; ++i) {
        const FhosPkgPackage *p = &graph->packages[i];
        for (j = 0; j < p->dep_count; ++j) {
            long di = find_pkg_index(graph, p->deps[j]);
            if (di != (long)i)
                adj[di][adj_count[di]++] = i; /* i 是 di 的后继 */
        }
    }

    /* Kahn：入度为 0 的节点（无前置）入队 */
    queue = (size_t *)malloc(n * sizeof(size_t));
    order_buf = (size_t *)malloc(n * sizeof(size_t));
    order_names = (char **)calloc(n, sizeof(char *));
    if (queue == NULL || order_buf == NULL || order_names == NULL) {
        dep_resolve_cleanup(graph, indeg, adj, adj_count, queue, order_buf, order_names);
        return FHOS_PKG_ERR_NO_MEMORY;
    }
    for (i = 0; i < n; ++i) {
        if (indeg[i] == 0)
            queue[tail++] = i;
    }

    /* 逐层出队：先处理前置，再把解锁的后继入队 → 被依赖者优先入序 */
    while (head < tail) {
        long u = (long)queue[head++];
        order_buf[produced] = (size_t)u;
        produced++;
        for (j = 0; j < (size_t)adj_count[u]; ++j) {
            long v = adj[u][j];
            indeg[v]--;
            if (indeg[v] == 0)
                queue[tail++] = (size_t)v;
        }
    }

    /* 环检测：产出数小于节点数说明存在环（有节点永远到不了 indeg=0） */
    if (produced < n) {
        dep_resolve_cleanup(graph, indeg, adj, adj_count, queue, order_buf, order_names);
        return FHOS_PKG_ERR_DEP_CYCLE;
    }

    /* 将内部索引转成包名字符串数组（order 由本函数分配，
     * 指向 packages 中已有的 name 常量，无需复制字符串本体） */
    for (i = 0; i < n; ++i)
        order_names[i] = (char *)graph->packages[order_buf[i]].name;

    graph->order = order_names;
    graph->order_count = n;

    free(order_buf);
    free(queue);
    free(indeg);
    free(adj);
    free(adj_count);
    return FHOS_PKG_OK;
}

void fhos_dep_graph_free(FhosDepGraph *graph)
{
    size_t i;
    if (graph == NULL)
        return;
    if (graph->order != NULL) {
        /* order 内元素指向 packages 中的常量字符串，本函数仅释放数组本体 */
        (void)i;
        free(graph->order);
        graph->order = NULL;
    }
    graph->order_count = 0;
}
