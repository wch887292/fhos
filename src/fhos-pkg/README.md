# fhos-pkg

fhos-pkg 是飞虹系统（fhos）的软件包管理器组件，提供命令行包管理入口与
依赖解析（拓扑排序 + 循环依赖检测）能力。

署名：
- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

- `fhos-pkg.c`：命令行主入口。解析 `install`、`remove`、`list`、`update`、
  `search` 与 `--help` 子命令，调用 `fhos-pkg.h` 声明的 `fhos_pkg_*` 系列
  函数，并将 `FhosPkgResult` 错误码转换为可读字符串输出。
- `fhos-dep.c`：依赖解析实现。对 `FhosDepGraph` 执行 Kahn 拓扑排序，
  检测循环依赖（返回 `FHOS_PKG_ERR_DEP_CYCLE`）与依赖缺失
  （返回 `FHOS_PKG_ERR_DEP_MISSING`），成功时按依赖优先顺序填充
  `graph->order`。
- `tests/test-dep.c`：依赖解析单元测试，使用标准 `assert` 覆盖线性依赖、
  菱形依赖与循环依赖三条场景。

## 编译方法

环境要求：Debian 12 (bookworm) / Linux x86_64，`gcc` 支持 C99，
仅使用 C 标准库，不依赖第三方库。

```sh
# 编译 fhos-pkg 可执行文件与 test-dep 测试程序
make all

# 编译并运行 test-dep，验证依赖解析
make test

# 清理构建产物
make clean
```

`make all` 产出：

- `fhos-pkg`：命令行可执行文件
- `tests/test-dep`：测试程序

## 依赖模型

依赖图由 `FhosDepGraph` 描述：

- `packages`：参与解析的软件包数组，每项为 `FhosPkgPackage`，
  包含包名 `name`、版本 `version`、依赖名数组 `deps` 与数量 `dep_count`。
- 依赖方向：若包 B 依赖包 A，则 A 必须先于 B 安装，解析结果中 A 排在 B 前。
- 解析规则：
  1. 若某包依赖的包不在 `packages` 集合内，返回 `FHOS_PKG_ERR_DEP_MISSING`；
  2. 若依赖关系存在环，返回 `FHOS_PKG_ERR_DEP_CYCLE`，`order` 保持为空；
  3. 成功时 `order` 为拓扑排序后的包名字符串数组，`order_count` 为元素个数，
     由 `fhos_dep_resolve` 内部分配，调用方使用完毕后必须调用
     `fhos_dep_graph_free` 释放。

## 使用示例

```sh
./fhos-pkg install curl
./fhos-pkg remove curl
./fhos-pkg list
./fhos-pkg update
./fhos-pkg search http
./fhos-pkg --help
```