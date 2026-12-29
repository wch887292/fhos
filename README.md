# fhos — 飞虹开源操作系统

## 署名

- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 项目定位

fhos 是一款开源操作系统，采用 Linux 内核 + 自研桌面 + Wine 兼容层的整体架构，目标是在保持 Linux 生态优势的同时，兼容运行 Windows 应用，降低用户迁移成本。

fhos 遵循 MIT 开源协议，完整许可文本见 [LICENSE](LICENSE)。

## 自研裸机内核（baremetal/，Stage1.7）

`baremetal/` 是 fhos 的另一条技术线：**从零自写的 x86-64 裸机内核**，不依赖 Linux 内核、不做 ReactOS 套壳，
引导链（512 字节 MBR + 实模式 Stage2 + 32 位早期引导 + 64 位长模式内核）全部自己实现。

当前能力（Stage1.7，均已实机验证）：

| 层 | 已实现 |
|---|---|
| 引导 | 自写 MBR/Stage2、E820 采集、A20、保护模式→PAE→长模式、四级页表身份映射 |
| 内核 | 64 位 IDT/GDT/TSS、PIT、PS/2 键盘、物理页位图、PML4 页表、串口 + VGA 控制台 + FhRPC |
| 存储 | PCI 枚举 → AHCI(SATA DMA) → 块层 → FAT32 只读 → VFS（`ls` / `cat` 真读盘上文件） |
| 进程 | PCB + TCB、轮转调度、阻塞/唤醒、SYSCALL/SYSRET 与 Nt* 路由 |
| 隔离 | 每进程独立 PML4 + CR3 切换、ring3 用户态、cpl3 越权访问只杀进程 |
| 并发 | 4 个 ring3 进程同队列轮转，切换时换 CR3 与 TSS.RSP0 |
| PE | PE32+/COFF 装载器：从 FAT32 读 EXEC.EXE，按节表铺开，入口跳 ring3 执行 |

构建与运行见 [baremetal/README.md](baremetal/README.md)，路线图见 [baremetal/docs/开发路线.md](baremetal/docs/开发路线.md)。
尚不包含：PE 导入表/重定位与 Win32 API 层、可写文件系统、图形界面、SMP。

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