# fhos-cli 统一集成入口

## 署名

- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

fhos-cli 是 fhos 项目的统一集成入口，把五大核心组件（fhos-kernel、fhos-pkg、fhos-desktop、fhos-win、fhos-harmony）串成一个可演示的 `fhos` 主命令。它对外提供两条能力：一是 `fhos doctor` 全组件自检，快速验证各组件能否正常协作；二是 `fhos version` 统一版本展示，方便发布与排障时核对组件版本。

## 子命令一览

| 子命令 | 说明 | 退出码 |
| --- | --- | --- |
| `fhos version` | 打印 fhos 版本与五大组件版本号 | 0 |
| `fhos doctor` | 执行全组件自检并输出自检报告 | 0 无 FAIL，1 有 FAIL |
| `fhos help` | 显示帮助说明 | 0 |
| `fhos`（无参数） | 同 `help` | 0 |
| `fhos <未知>` | 打印错误与用法 | 2 |

## doctor 自检项清单与判定规则

`fhos_cli_doctor` 依次执行以下五项自检，每项结果写入报告并统计 pass/fail/skip 数量：

- **kernel**：内核冒烟。初始化内核后创建两个进程，验证调度器能选出下一个进程，验证内存分配与释放成功，验证系统调用注册与分发返回预期值。全部成功为 PASS，任一失败为 FAIL。
- **pkg-dep**：依赖解析冒烟。构造线性依赖图 a 依赖 b、b 依赖 c，调用依赖解析后验证拓扑序为 c、b、a。成功 PASS，失败 FAIL。
- **desktop**：桌面冒烟。初始化桌面后添加一个窗口，验证任务栏项正确生成，再关闭窗口成功。成功 PASS。
- **win-pe**：PE 解析冒烟。参考 `src/fhos-win/tests/test-pe.c` 的合成方式构造最小合法 PE32 内存映像缓冲，调用 PE 解析函数验证成功。成功 PASS；若确认纯标准库下无法合成，则置 SKIP 并写明原因。
- **harmony**：HAP 解析冒烟。参考 `src/fhos-harmony/tests/test-hap.c` 的合成方式构造最小 stored 条目 ZIP 缓冲，调用 HAP 解析函数验证成功。成功 PASS；同上不可行则置 SKIP。

判定规则：报告存在任何 FAIL 时，`fhos_cli_doctor` 返回 `FHOS_CLI_ERR_CHECK_FAILED`；全部 PASS 或含 SKIP 无 FAIL 时返回 `FHOS_CLI_OK`。

## 链接约束说明

`fhos-pkg.c` 与 `fhos-win.c` 内部各含一个 `main` 函数（作为各组件的独立可执行演示程序）。若把这两个文件链入 `fhos` 可执行文件，会出现重复的 `main` 符号，导致链接失败。因此 fhos-cli 的 `Makefile` 只链入以下五个无 `main` 的实现文件：

- `../../src/fhos-pkg/fhos-dep.c`
- `../../src/fhos-win/fhos-pe.c`
- `../../src/fhos-harmony/fhos-hap.c`
- `../../desktop/fhos-desktop.c`
- `../../src/fhos-kernel/fhos-kernel.c`

`main.c` 仅作为 `fhos` 可执行文件的入口，调用 `fhos_cli_run` 后把退出码原样返回。

## 文件结构

```
src/fhos-cli/
  - fhos-cli.h        公共 API、错误码枚举、自检报告结构
  - fhos-cli.c        自检与命令行入口实现
  - main.c           fhos 可执行文件入口
  - tests/
    - test-cli.c     单元测试，覆盖自检报告与退出码约定
  - Makefile         all / test / cli / clean 目标
  - README.md        本说明文档
```

## 编译运行

在 `src/fhos-cli` 目录下执行：

```
make test
```

编译并运行单元测试，验证自检报告内容与命令行退出码约定，全部断言通过后退出码为 0。

构建 `fhos` 可执行文件：

```
make cli
```

运行示例：

```
./fhos doctor
./fhos version
./fhos help
```

`fhos doctor` 会逐项打印自检结果与汇总行，退出码 0 表示无 FAIL，1 表示存在 FAIL。`fhos version` 打印 fhos 与五大组件版本号。

清理构建产物：

```
make clean
```
