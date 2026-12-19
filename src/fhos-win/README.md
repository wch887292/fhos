# fhos-win — 飞虹 Windows 应用兼容层

## 署名

- 公司：晋江市虹启智信息咨询工作室
- 中心：飞扬研发中心
- 负责人：吴赐虹

## 组件职责

`fhos-win` 是 fhos 的 Windows 应用兼容层，基于 Wine 桥接运行 Windows 可执行文件
（.exe/.dll），并提供 PE（Portable Executable）文件解析能力，使常见 Windows
应用可以直接在 fhos 上运行，降低用户迁移成本。

与 `fhos-pkg`（包管理器）并列，是 fhos 的三大核心组件之一。

## 模块结构

| 文件 | 职责 |
|---|---|
| `fhos-win.h` | 公共 API、`FhosWinResult` 错误码、`FhosPeImage` 结构体 |
| `fhos-pe.c` | `fhos_pe_parse` / `fhos_pe_image_free`：PE 字节流解析（骨架级，不依赖 Wine） |
| `fhos-win.c` | 命令行主入口 + `fhos_win_load_pe` / `fhos_win_run`（Wine 桥接） |
| `tests/test-pe.c` | PE 解析单元测试（最小合法 PE + 4 类坏头 + 空指针） |

## PE 解析算法

`fhos_pe_parse` 按 PE 规范逐层校验并解析内存中的 PE 字节流：

1. 校验 MZ 签名（`'MZ'`，`data[0..1]`）；
2. 读取 DOS 头 `e_lfanew`（偏移 `0x3C`）得 PE 头偏移；
3. 校验 PE 签名 `"PE\0\0"`（小端 `0x00004550`）；
4. 解析 `IMAGE_FILE_HEADER`（机器类型、节数、可选头大小）；
5. 按可选头 Magic 分支（PE32 `0x010B` / PE32+ `0x020B`）读取入口点与镜像基址
   （PE32+ 在偏移 24 读 64 位，PE32 在偏移 28 读 32 位）；
6. 解析节表（每个 `IMAGE_SECTION_HEADER` 40 字节），填充 `image->sections`。

任何越界或签名不符均返回 `FHOS_WIN_ERR_BAD_PE`。

## 编译与验证

目标平台 Debian 12 / Linux x86_64，仅 C 标准库（`fork`/`exec` 用 `<unistd.h>`）。

```bash
make all    # 编译 PE 解析测试 + 主程序
make test   # 运行 PE 解析单元测试
make clean
```

> 本机 Windows/MinGW 下验证：PE 解析核心（`fhos-pe.c` + `tests/test-pe.c`）
> 纯标准库、平台无关，可直接编译运行验证；`fhos-win.c` 的 Wine 桥接依赖
> Linux 的 `fork`/`execvp`/`WNOHANG`，在目标系统编译。

## Wine 桥接

`fhos_win_run` 通过 `fork`/`execvp` 调用 `wine <path>`。若系统未安装 Wine，
子进程以退出码 127 返回，父进程据此返回 `FHOS_WIN_ERR_WINE_NOT_FOUND`。
