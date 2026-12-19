# fhos — 飞虹开源操作系统

## 署名

- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 项目定位

fhos 是一款开源操作系统，采用 Linux 内核 + 自研桌面 + Wine 兼容层的整体架构，目标是在保持 Linux 生态优势的同时，兼容运行 Windows 应用，降低用户迁移成本。

fhos 遵循 MIT 开源协议，完整许可文本见 [LICENSE](LICENSE)。

## 核心组件

### fhos-pkg 包管理器

fhos-pkg 是 fhos 自研的包管理器，负责软件包的安装、卸载、升级、依赖解析与仓库管理，为系统提供统一、可靠的软件分发与更新机制。

### fhos-win 兼容层

fhos-win 是基于 Wine 的 Windows 应用兼容层，负责在 fhos 上加载并运行 Windows 可执行程序，提供 Win32 API 映射、注册表模拟与系统 DLL 支持，使常见 Windows 应用可以直接在 fhos 中运行。

## 目录结构

- `src/fhos-pkg`：fhos-pkg 包管理器源码
- `src/fhos-win`：fhos-win 兼容层源码
- `src/fhos-harmony`：HAP 解析与 ArkUI 桥接骨架
- `src/fhos-kernel`：内核骨架（进程/调度/内存/系统调用模型）
- `src/fhos-cli`：统一入口 `fhos`（doctor / version）
- `desktop`：自研桌面环境源码
- `etc`：系统配置文件
- `docs`：项目文档
- `scripts`：构建与辅助脚本

## 文档

- 使用说明（安装、使用、排错）：[docs/使用说明.md](docs/使用说明.md)
- 技术说明书（架构、构建链、安装器与引导设计）：[docs/技术说明书.md](docs/技术说明书.md)
- 虚拟机安装指南：[docs/VM-INSTALL.md](docs/VM-INSTALL.md)

## 构建

构建步骤详见 [BUILD.md](BUILD.md)。