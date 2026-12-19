/*
 * test-dep.c - fhos_dep_resolve 单元测试
 *
 * 署名：
 * - 公司：晋江市虹启智信息咨询工作室
 * - 中心：飞扬研发中心
 * - 负责人：吴赐虹
 *
 * 使用标准 assert 验证依赖解析：
 *   1. 线性依赖：a -> b -> c，解析顺序应为 c, b, a
 *   2. 菱形依赖：d 依赖 b、c，b、c 均依赖 a，解析顺序 a 在最前
 *   3. 循环依赖：a <-> b，应返回 FHOS_PKG_ERR_DEP_CYCLE
 * 目标平台：Debian 12 / Linux x86_64，C99，仅标准库。
 */

#include "fhos-pkg.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_linear(void)
{
    const char *a_deps[] = { "b" };
    const char *b_deps[] = { "c" };
    const char *c_deps[] = { NULL };
    FhosPkgPackage pkgs[] = {
        { "a", "1.0.0", a_deps, 1 },
        { "b", "1.0.0", b_deps, 1 },
        { "c", "1.0.0", c_deps, 0 }
    };
    FhosDepGraph graph;
    FhosPkgResult rc;
    size_t i;

    memset(&graph, 0, sizeof(graph));
    graph.packages = pkgs;
    graph.package_count = 3;

    rc = fhos_dep_resolve(&graph);
    assert(rc == FHOS_PKG_OK);
    assert(graph.order_count == 3);
    assert(strcmp(graph.order[0], "c") == 0);
    assert(strcmp(graph.order[1], "b") == 0);
    assert(strcmp(graph.order[2], "a") == 0);

    fhos_dep_graph_free(&graph);
    assert(graph.order == NULL);
    assert(graph.order_count == 0);

    (void)i;
}

static void test_diamond(void)
{
    const char *a_deps[] = { NULL };
    const char *b_deps[] = { "a" };
    const char *c_deps[] = { "a" };
    const char *d_deps[] = { "b", "c" };
    FhosPkgPackage pkgs[] = {
        { "a", "1.0.0", a_deps, 0 },
        { "b", "1.0.0", b_deps, 1 },
        { "c", "1.0.0", c_deps, 1 },
        { "d", "1.0.0", d_deps, 2 }
    };
    FhosDepGraph graph;
    FhosPkgResult rc;
    size_t i;

    memset(&graph, 0, sizeof(graph));
    graph.packages = pkgs;
    graph.package_count = 4;

    rc = fhos_dep_resolve(&graph);
    assert(rc == FHOS_PKG_OK);
    assert(graph.order_count == 4);
    assert(strcmp(graph.order[0], "a") == 0);
    /* b、c 均依赖 a，二者顺序可互换，但都必须在 d 之前 */
    for (i = 1; i < 3; ++i) {
        assert(strcmp(graph.order[i], "b") == 0 ||
               strcmp(graph.order[i], "c") == 0);
    }
    assert(strcmp(graph.order[3], "d") == 0);

    fhos_dep_graph_free(&graph);
}

static void test_cycle(void)
{
    const char *a_deps[] = { "b" };
    const char *b_deps[] = { "a" };
    FhosPkgPackage pkgs[] = {
        { "a", "1.0.0", a_deps, 1 },
        { "b", "1.0.0", b_deps, 1 }
    };
    FhosDepGraph graph;
    FhosPkgResult rc;

    memset(&graph, 0, sizeof(graph));
    graph.packages = pkgs;
    graph.package_count = 2;

    rc = fhos_dep_resolve(&graph);
    assert(rc == FHOS_PKG_ERR_DEP_CYCLE);
    assert(graph.order == NULL);
    assert(graph.order_count == 0);

    fhos_dep_graph_free(&graph);
}

int main(void)
{
    test_linear();
    test_diamond();
    test_cycle();
    printf("test-dep: 全部断言通过\n");
    return 0;
}