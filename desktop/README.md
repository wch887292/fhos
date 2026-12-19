# fhos-desktop - fhos 自研桌面核心

署名：
- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

fhos-desktop 是 fhos 自研桌面环境的骨架级核心组件，负责管理桌面窗口
与任务栏项的数据结构与基本逻辑。当前阶段为纯数据层实现，不涉及任何
图形系统调用。

核心职责包括：
- 桌面实例的初始化与销毁
- 窗口的新增、关闭、置顶
- 任务栏项的生成与刷新
- 窗口 id 的自增分配
- 容量上限与越界防护

## 骨架级说明

本组件为骨架级实现，仅包含数据结构与逻辑层，不依赖 X11 或 GTK，
可在 Windows MinGW gcc 下以 `-std=c99 -Wall -Wextra` 编译通过。

窗口与任务栏项均使用带容量上限的堆内存数组管理，所有函数含边界判断，
不存在未定义引用。

## X11 后端说明（后续阶段）

X11 后端作为后续阶段接入，当前以注释占位。后续阶段将：
- 在 fhos-desktop.c 中引入 X11 头文件与图形系统调用
- 将窗口的 visible / topmost 等状态同步到真实 X11 窗口属性
- 实现窗口事件循环与 X11 事件回调
- 保持现有公共 API 不变，仅扩展内部实现

## 构建方式

### 编译测试程序

```bash
make all
```

### 编译并运行测试

```bash
make test
```

### 清理构建产物

```bash
make clean
```

### 手动编译（MinGW gcc）

```bash
gcc -std=c99 -Wall -Wextra -I. -o tests/test-desktop fhos-desktop.c tests/test-desktop.c
```

### 手动编译（Debian 12 gcc）

```bash
gcc -std=c99 -Wall -Wextra -I. -o tests/test-desktop fhos-desktop.c tests/test-desktop.c
```

## 文件清单

| 文件 | 说明 |
|------|------|
| fhos-desktop.h | 公共头文件，定义错误码、结构体与接口声明 |
| fhos-desktop.c | 核心实现，含 6 个接口函数 |
| tests/test-desktop.c | 自包含单元测试，含 4 组断言 |
| Makefile | 构建脚本，含 all / test / clean 三个 target |
| README.md | 本说明文档 |

## 依赖

- C 标准库（stdio.h / stdlib.h / string.h）
- C99 标准
- 无第三方依赖
