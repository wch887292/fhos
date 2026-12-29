# FhOS 自研内核升级计划（Stage1.8 起）

口径说明：工作量按"我一个人＋AI 结对"的颗粒度估算，只写能验收的产出，不写愿景。

## 已完成基线（Stage1.7）

自写引导链 → 64 位长模式内核 → 页表/进程/调度 → ring3 隔离 → AHCI 真读盘 → FAT32 只读
→ 多进程 CR3 切换 → PE32+ 装载执行。离线校验 163/163。

## 当前最大缺口（实事求是的排序）

| 缺口 | 后果 | 优先级 |
|---|---|---|
| 文件系统只读 | 系统存不住任何东西，PE 只能跑内置映像 | P0 |
| 内存只能整块 2MB 映射 | 用户态没有堆，PE 映像 >2MB 就装不进 | P0 |
| PE 无导入表/Win32 层 | 只能跑"只调 int 0x80"的自制 PE，跑不了真 Windows 程序 | P0（但依赖前两项） |
| 无图形 | 只有 VGA 文本，演示价值受限 | P1 |
| 无 CI | 每次靠人手跑校验 | P0（成本最低） |
| 无 SMP | 单核，功能上不阻塞 | P2 |

## Stage1.8「能存能跑」—— 4 个可独立验收的包

### 1.8.1 可写 FAT32 + 块层回写
- 写入路径：目录项新建/簇链分配/双 FAT 同步/FSInfo 更新；`write`/`mkdir`/`rm` 命令
- 验收：`echo hello > A.TXT` 后重启系统仍能 `cat A.TXT` 读到
- 预计 3–4 天

### 1.8.2 按需分页 + 用户态堆
- 4KB 页映射路径（不再只走 2MB 大页）、#PF 处理、`brk`/`mmap` 语义最小实现
- 验收：用户程序申请 8MB 堆并读写不崩；PE 映像上限从 2MB 放开
- 预计 4–5 天

### 1.8.3 PE 导入表 + 最小 Win32 ABI
- 解析 `.idata`（导入目录、IAT 填充）、导出表按名字查找
- kernel32 桩：`GetStdHandle`/`WriteFile`/`ReadFile`/`ExitProcess`/`GetModuleHandle`/`LoadLibrary`/`GetProcAddress`
- 验收：用 mingw 交叉编译的 `hello.exe`（调 `WriteFile` 到 stdout）在 FhOS 里打出字
- 预计 1–2 周（这是通往"兼容 Windows 应用"的第一道真门）

### 1.8.4 GitHub Actions CI
- `make check`（163 项）在 ubuntu-latest 上跑，提交即校验；再补 `make` 全量构建
- 验收：仓库每次 push 有绿勾，坏的提交立刻暴露
- 预计半天

## Stage1.9「像桌面」

- VBE/VESA framebuffer + 字体渲染 + 窗口合成 + PS/2 鼠标（预计 1 周）
- ntdll 层：`NtCreateFile`/`NtReadFile`/`NtAllocateVirtualMemory` 映射到内核实现（预计 1 周）
- 目标：跑起一个带窗口的 Windows 小程序（如自写的 Win32 计算器）

## Stage2「鸿蒙侧」（用户既定路线 B）

- Linux ABI 子集：syscall 号映射 + `ELF` 装载（复用 1.8.2 的按需分页）
- OH 用户态容器：把 OpenHarmony 的 init/ability 运行环境装进去
- 这是"兼容鸿蒙 HAP"的现实路径；路线 A（自研 ArkTS 字节码引擎）成本高 3–5 倍，不建议先做

## 建议的下一步（我的判断）

先做 **1.8.4 CI（半天）** → **1.8.1 可写文件系统（3–4 天）** → **1.8.2 按需分页** → **1.8.3 PE 导入表**。
理由：CI 半天投入换来后续每次改动的白盒保护；写盘是所有后续能力的地基；PE 导入表必须等前两项落地才有意义。
