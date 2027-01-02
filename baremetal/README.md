# Fhzfhos 64-bit

[![ci](https://github.com/wch887292/fhos/actions/workflows/ci.yml/badge.svg)](https://github.com/wch887292/fhos/actions/workflows/ci.yml)

独立自研的 **x86-64 操作系统内核**，不依赖 Linux、不依赖 ReactOS，也不需要 GRUB —— 引导器是自己写的 512 字节 MBR + 32 位早期引导。

内核主体全部运行在 **64 位长模式（Long Mode）**：64 位数据模型、四级页表、64 位中断门、64 位物理地址与帧号。引导链中的 16 位实模式 / 32 位保护模式只是 x86-64 硬件规定的启动过渡路径（任何 x86-64 系统都要经历），进入长模式后即不再返回 32 位。

构建产物 `build/fhos.img` 是裸磁盘镜像，`dd` 写入 U 盘即可在普通 PC 上从 BIOS 启动；同一份镜像也能在 QEMU(x86_64) 里跑。

```
当前阶段（Stage2.2f1b）：PE 窗口合成——新增 `wincomp` 窗口表面/合成器，`pewindow=1` 时 `FillRect/TextOut` 重定向进按进程绑定的客户区离屏表面，`ReleaseDC` 统一加标题栏/外框贴到 wm 桌面；`WND.EXE` 空格变色、q 退出回收，`make wnd-test` 七点像素全中，`make check` 441 项全过；下一步 f1c 做 wm×PE 调度交织、输入焦点与鼠标命中。（Stage2.2f1a：纯内存 `surf` 离屏表面 + `gfx_blit_pixels` 桌面叠加，`make surf-test`；Stage2.2e：E0/VK 完整键盘与可编辑文本框 `make edit-test`；Stage2.2d：PE 退出→回收→wm 接管 `make handoff-test`；Stage2.2c：74 号阻塞等待 + `GetMessageA/PeekMessageA`；Stage2.2b：73 号键盘消息；Stage2.2a：GUI PE 经 user32/gdi32 画窗；Stage2.1：65-72 号文件调用与 Win32 文件 API；Stage2.0：多级路径/cwd 与目录操作）
已具备：长模式内核 + 进程对象 + 调度 + SYSCALL/SYSRET 与 Nt* 路由 + PCI/AHCI(SATA DMA 读/写)
        + VFS/FAT32 读写（ls / cat / write 真读写真盘）+ 用户段/TSS + ring3 调用 + 每进程独立 PML4
        + 4 个 ring3 进程同队列轮转、切换时换 CR3 与 TSS.RSP0 + PE32+ 映像从 FAT32 装载后 ring3 执行
        + 用户堆按需分页（heap 命令：8MB 窗口、8192 次缺页逐页补）+ PE 映像 32MB 窗口逐页铺开
        + PE 导入表解析 + 用户态 stub 页 + 最小 Win32 ABI（KERNEL32 9 个符号），
          mingw-w64 交叉编译的真 hello.exe 在 Fhzfhos 上跑起来并打出中文/英文输出
        + 用户态 CRT 支撑库 fhcrt（49 个导出符号：__tmainCRTStartup 链路所需的 msvcrt/KERNEL32
          全解析）+ TEB/TLS（NT_TIB 布局 + GS base）+ 按值传字符 syscall，
          标准 `#include <stdio.h>` + 普通 `main()` 的程序不写 `_start` 也能跑，printf 真出字
        + 任意 ImageBase 装载：解析 `.reloc`（DIR64/HIGHLOW）做基址搬迁，
          mingw 默认基址 0x140000000 的程序不用任何 `-Wl` 参数，直接编、直接丢进卷、直接跑
        + 用户态文件 I/O：fopen/fclose/fread/fwrite/fseek/ftell/fgets/fputs 一族（写流内存攒、fclose 一次性落盘）
        + 自实现浮点格式化 %f/%e/%g（不依赖 libm），进 64 位前开 CR4.OSFXSR 让 SSE 可用
        + 目录遍历：mingw `<dirent.h>` 的 opendir/readdir 真能用（补 msvcrt 的 _findfirst64 一族），
          Win32 FindFirstFileA/FindNextFileA/FindClose/GetFileAttributesA 走同一后端
        + 真追加写：fopen("a") 在簇链尾部续写（补链尾空隙 + 申请新簇 + 改目录项 size），不覆盖旧内容
        + 线性帧缓冲图形核心：PCI 找显示控制器、Bochs VBE 设 1024x768x32、映射 BAR0，
          gfx_pixel/fill_rect/frame_rect/text（DejaVu 渲染的 8x16 ASCII 字库）直接写真显存，
          QEMU 无头截图验证彩条/窗口/按钮/文字；控制台输入 `gfx` 进入图形自检画面
        + user32/gdi32 真画布子集：57..64 号系统调用承接 DC、纯色画刷、矩形填充、
          文字颜色/背景模式/背景色/TextOutA；COLORREF 按 0x00BBGGRR 转换，GDI 状态按进程隔离，
          进程退出自动回收；修复 Win64 桩未保存 RDI/RSI 与 MMIO 映射误切进程 CR3 两个 ABI/页表问题
        + 内核态 TCB 由调度器持有、命令等待循环每轮强制回内核页表并加看门狗（user→mp→heap→pe 连续跑不再卡死）
        + 2MB 块按 2MB 归还、内核栈整块（4 页）回收，消除分配记账错配
        + GitHub Actions CI（每次 push 自动构建 + 350 项离线校验 + 产物 artifact）
尚不包含：RegisterClass/CreateWindowEx/GetMessage 等完整 USER32 窗口 API（当前 WM 是内核内的系统桌面，不是 Win32 窗口系统）、控件与裁剪区域、窗口缩放与最小化、多显示器、SMP（后续阶段）；文件系统仍只有 8.3 短名（无长文件名/中文）、无文件权限位与块缓存，cwd 与最近错误码仍是内核单会话全局（多进程前需进程化）
```

## 分层架构

```
┌─────────────────────────────────────────────────────────┐
│  kernel64（64 位长模式主内核，链接 0x1C000）              │
│  控制台/串口/GDT/IDT/PIC/PIT/键盘/PMM/页表/进程线程调度/VFS/RPC/系统调用 │
├─────────────────────────────────────────────────────────┤
│  boot32（32 位保护模式早期引导，链接 0x10000）            │
│  建 PML4/PDPT 大页身份映射 → PAE → EFER.LME → 开分页      │
│  → lgdt64 → 远跳 64 位入口                                │
├─────────────────────────────────────────────────────────┤
│  Stage2（16 位实模式加载器）                               │
│  读 boot32 + kernel64 → 采集 E820 → 开 A20 → 保护模式跳转  │
├─────────────────────────────────────────────────────────┤
│  MBR（512 字节，BIOS 读入 0x7C00）                         │
└─────────────────────────────────────────────────────────┘
```

## 目录结构

```
Fhzfhos/
├── Makefile                  一键构建（32 位引导 + 64 位内核双目标）
├── boot/
│   ├── mbr.S                 MBR：读 Stage2 并跳转
│   └── stage2.S              实模式加载器：读两段镜像、E820、保护模式
├── boot32/                   32 位早期引导
│   ├── entry32.S             入口（0x10000），清 BSS
│   ├── paging.c              PML4/PDPT/PD 三层表，2MB 大页身份映射
│   ├── longmode.S            PAE/LME/PG 切换 + GDT64 + 远跳
│   ├── linker.ld
│   └── boot32.h
├── user/                     ring3 用户程序
│   ├── user_prog.S           并发测试程序（3 轮 yield + mode=1 越权探针）
│   └── pe_prog.S             PE32+ 测试程序（由 mkpe.py 打包成 EXEC.EXE）
├── kernel64/                 64 位主内核（链接 0x1C000）
│   ├── entry64.S             长模式入口，清 BSS，建栈
│   ├── isr64.S               64 位异常/IRQ 桩
│   ├── context.S             线程上下文切换（switch_to）
│   ├── proc.h / proc.c       进程 PCB：PID、独立页表根、线程链表、句柄表
│   ├── syscall.h             Nt* 调用号定义
│   ├── syscall_entry.S       SYSCALL 入口（换栈 + 寄存器保存/恢复，sysretq）
│   ├── syscall.c             MSR 配置（EFER.SCE/STAR/LSTAR/FMASK）+ Nt 路由表
│   ├── usermode.h/.c         加载用户程序、建用户页与栈、设 TSS.RSP0、spawn
│   ├── usermode_enter.S      iretq 切 ring3
│   ├── kmain64.c             主流程 + 命令行
│   ├── kernel.h              类型、端口 IO、全局声明
│   ├── console.c             VGA 文本控制台 + printf
│   ├── serial.c              COM1 串口驱动
│   ├── gdt.c                 64 位 GDT + 用户段 + TSS
│   ├── idt.c                 64 位中断门（16 字节）+ 异常分发
│   ├── pic.c / pit.c / keyboard.c
│   ├── pmm.c                 物理页位图分配器（64 位 PFN）
│   ├── paging64.c            四级页表（PML4/PDPT/PD），身份映射 + 用户重映射
│   ├── thread.h / thread.c    线程 TCB、就绪链表、轮转调度、阻塞/唤醒/时间片、
│   │                          用户线程初始 iretq 帧、切换时换 CR3 与 TSS.RSP0
│   ├── umsched.h / umsched.c 多进程并发：每进程独立地址空间 + 回收 + PE 运行入口
│   ├── pe.h / pe.c           PE32+/COFF 装载器（DOS 头→COFF→PE32+→节表铺开）
│   ├── pci.h / pci.c         PCI 配置空间枚举，定位 AHCI 控制器、取 BAR
│   ├── ahci.h / ahci.c       AHCI(SATA) 驱动：端口初始化、IDENTIFY、READ DMA EXT
│   ├── blk.c                 块设备读取层（后端 AHCI）
│   ├── fat32.c               FAT32 只读解析（BPB/目录/簇链）
│   ├── vfs.h / vfs.c         VFS 抽象 + fd 表 + open/read/seek/close
│   ├── fhrpc.c               FhRPC 串口协议
│   ├── string.c
│   └── linker.ld
├── tools/
│   ├── mkimg.py              镜像打包（四段）
│   ├── mkfat32.py            FAT32 卷生成（--file NAME:path，8.3 短名）
│   ├── mkpe.py               把机器码包装成最小 PE32+（ImageBase 0x8000000000）
│   ├── verify.py             结构 + 协议 + 符号 + 宿主单元测试调度（119 项）
│   ├── hosttest/             宿主单元测试（真实执行内核代码）
│   │   ├── host_paging_test.c  页表遍历/PS 层级/US 传播（27 项）
│   │   ├── host_gdt_test.c     GDT/TSS 描述符字节级（32 项）
│   │   └── host_pmm_test.c     2MB 对齐独占分配（12 项）
│   └── fhrpc_client.py       fhcode 侧串口客户端
└── docs/
    ├── 烧录与实机启动.md
    ├── FhRPC协议.md
    └── 开发路线.md
```

> `kernel/` 目录保留为 Stage0 的 32 位参考存档，不再参与当前构建。

## 构建

需要 `gcc`（同时支持 `-m32` 和 `-m64`）、`ld`、`objcopy`、`python3`。

```bash
make            # 生成 build/fhos.img
make check      # 结构验证 + 宿主单元测试（会真的编译运行内核代码片段）
make clean
```

> `make check` 里的宿主单元测试不是 grep 源码，而是把 `paging64.c` / `gdt.c` / `pmm.c`
> 拿到 Linux 用户态真实执行，再用按 Intel SDM 规则写的页表遍历器检查表结构。
> 这类测试能抓到"PS 位放错层级"这种编译期完全发现不了、上机必崩的错误。

构建会强制检查：

1. MBR 正好 512 字节且带 `0x55AA` 签名
2. Stage2 不超过 31 扇区
3. boot32 不超过 48KB
4. kernel64 不超过 256KB
5. 两个 ELF 的入口地址、段窗口与引导器加载位置自洽

## 磁盘布局

| 区域 | LBA | 大小 | 物理加载位置 |
|---|---|---|---|
| MBR | 0 | 512 B | 0x7C00 |
| Stage2 | 1 – 31 | 15.5 KB | 0x7E00 |
| boot32 | 32 – 127 | 48 KB | 0x10000 |
| kernel64 | 128 – 639 | 256 KB | 0x1C000 |

镜像总大小 327680 字节（640 扇区）。

> kernel64 固定放在 1MB 内的 0x1C000：实模式段寄存器只有 16 位，无法直接寻址 1MB 以上；2MB 以上的加载需要 unreal mode 或在保护模式下读盘，留到后续阶段。

## 启动流程

```
BIOS
 └─ 加载 MBR 到 0x7C00
     └─ MBR：INT13h/AH=42h 读 LBA1-31 到 0x7E00，远跳
         └─ Stage2：
             ├─ 读 boot32（LBA32，96 扇区）到 0x10000
             ├─ 读 kernel64（LBA128，512 扇区）到 0x1C000
             ├─ INT15h/E820 内存映射写到 0x5000
             ├─ 开 A20
             └─ 装 GDT → CR0.PE=1 → 保护模式 → 跳 0x10000
                 └─ boot32：
                     ├─ 建 PML4[0] → PDPT[0] → PD（512 个 2MB 大页，身份映射前 1GB）
                     ├─ CR4.PAE=1
                     ├─ CR3 = PML4
                     ├─ EFER.LME=1（MSR 0xC0000080）
                     ├─ CR0.PG=1
                     ├─ lgdt64
                     └─ 远跳 0x1C000（64 位）
                         └─ kernel64：清 BSS → 建栈 → GDT/IDT/PIC/PIT/键盘/PMM/FhRPC → 开中断 → shell
```

## 内核提供的能力

- **64 位长模式**：内核全部跑在 64 位环境，四级页表身份映射覆盖 E820 全部可用内存（2MB 大页）
- **VGA 文本控制台**：80×25，自动滚屏，自带 `printf`（`%d %u %x %p %c %s`，无浮点）
- **串口**：COM1 @ 115200 8N1，轮询发送 + 中断接收
- **中断**：64 位 GDT/IDT，CPU 异常打印编号、错误码、RIP 并停机；IRQ 走统一分发
- **定时器**：PIT 100Hz，`pit_ticks()` / `pit_sleep_ms()`
- **键盘**：ScanCode Set 1 → ASCII，Shift / CapsLock，环形缓冲
- **内存管理**：解析 E820，64 位 PFN 位图管理，4KB 页粒度，分配/释放单页
- **进程与调度**：PCB 进程对象（PID、独立页表根、线程链表、句柄表）；TCB + 就绪链表 + 轮转调度，阻塞/唤醒、时间片递减，上下文切换挂时钟片；idle 线程
- **系统调用**：配置 EFER.SCE / LSTAR MSR，SYSCALL 入口 + SYSRETQ 返回，Nt* 路由表（取 PID / 让出 / 退出 / 文件读写桩）
- **存储驱动**：PCI 枚举定位 AHCI 控制器，映射 ABAR，HBA/端口初始化，HBA DMA 读（READ DMA EXT，LBA48）、IDENTIFY 取容量与型号
- **VFS / FAT32**：vnode 抽象 + fd 表 + open/read/seek/close；FAT32 BPB/目录项/簇链只读解析，按扇区扫描不经整簇缓冲
- **FhRPC**：串口帧协议，心跳、日志、远程指令、内存读取（64 位地址）
- **用户态隔离**：用户段 + TSS，用户程序加载到 0x400000、栈顶 0x800000，页表 US 位隔离，`iretq` 进 CPL=3，`int 0x80` 回调内核

控制台命令：`help` `info` `mem` `disk` `ticks` `cpu` `clear` `reboot` `user`

## ring3 用户态（Stage1.5）

`user` 命令启动第一个用户程序。它不是内核里的一段函数，而是**独立编译、链接到 0x400000 的二进制**，
被复制进一块 2MB 对齐的物理页，再以 US=1 映射到用户虚拟地址，最后用 `iretq` 把 CPU 丢进 CPL=3。

```
内核态 (ring0)                          用户态 (ring3)
────────────────────────────────────────────────────────────
pmm_alloc_2m()      拿 2MB 对齐物理页
memcpy 用户程序
paging_map_user(0x400000, pa, 2MB)   ──►  US=1
paging_map_user(0x600000, pa2, 2MB)  ──►  US=1（用户栈）
tss_set_rsp0(ring0_stack+8192)           ring3 中断时 CPU 用这个栈
sched_set_enabled(0)                     用户程序不在线程池里，暂停轮转
usermode_enter(0x400000, 0x800000)
        │
        └── iretq（压 SS=0x1B, RSP, RFLAGS, CS=0x23, RIP）
                                    │
                                    ├─ mov $6,%rax; lea msg(%rip),%rdi
                                    ├─ int 0x80 ─────► 内核打印
                                    ├─ 返回 CPL=3，继续执行
                                    └─ 自旋
```

隔离是真的：用户页 US=1，内核页 US=0，ring3 访问内核页会触发 `#PF`。

**几个必须踩对的硬件细节**（踩错就是三重故障，而且极难定位）：

| 细节 | 原因 |
|---|---|
| 用户数据段排在用户代码段之前 | `SYSRET` 按 `SS=STAR[63:48]+8`、`CS=STAR[63:48]+16` 算选择子 |
| TSS 描述符是 16 字节，`base[32:63]` 在第 8-11 字节 | 和普通 8 字节段描述符布局不同 |
| 2MB 大页的 PS 位只能放在 PD 层 | 放在 PDPT 层就成了 1GB 页，物理地址必须 1GB 对齐 |
| `iretq` 不恢复 DS/ES | 回 ring3 前必须手动改回 0x1B，否则第一次数据访问就 #GP |
| `SYSCALL` 不切换栈 | 入口必须自己把 RSP 换成内核栈 |
| ring3 中断要用 TSS.RSP0 | 否则 CPU 没有内核栈可压，直接三重故障 |
| 进 ring3 前挂起轮转 | 用户程序不在就绪链表里，被切走就再也回不来 |

## 与 fhcode 对接

```bash
# Linux / macOS
python3 tools/fhrpc_client.py --port /dev/ttyUSB0 ping
python3 tools/fhrpc_client.py --port /dev/ttyUSB0 info
python3 tools/fhrpc_client.py --port /dev/ttyUSB0 print "hello from fhcode"
python3 tools/fhrpc_client.py --port /dev/ttyUSB0 memdump 0x1C000 64
python3 tools/fhrpc_client.py --port /dev/ttyUSB0 monitor

# Windows
pip install pyserial
python tools\fhrpc_client.py --port COM3 ping
```

QEMU 命名管道：

```bash
qemu-system-x86_64 -drive file=build/fhos.img,format=raw -serial pipe:/tmp/fhos -m 256
python3 tools/fhrpc_client.py --port /tmp/fhos.in ping
```

## 已知边界

- 只支持 **Legacy BIOS**，UEFI 需开 CSM。UEFI 原生引导在后续阶段。
- **用户态隔离已生效但地址空间尚未按进程隔离**：内核与用户共用低半区页表，靠 PTE 的 US 位区分特权级（ring3 访问内核页触发 #PF）。多进程各自独立页表 + CR3 切换留到下一阶段。
- 线程调度目前是单页内核栈；优先级字段已预留但未参与调度，无抢占策略；阻塞/唤醒链路已就位，待真机验证。
- **进程地址空间尚未真正隔离**：进程 PCB 与独立 PML4 已建，新进程页表当前复制内核身份映射、CR3 暂不切换；低半区用户态映射、CR3 切换与用户栈/内核栈切换留待用户态阶段。
- **系统调用**：`int 0x80` 与 `SYSCALL` 两条路径都通，STAR/LSTAR/FMASK 已配置，SYSCALL 入口已做换栈；文件读写桩仍返回 -1，待接 VFS。
- **全部运行时代码至今未在真实 CPU/QEMU 上跑过**：宿主单元测试只覆盖页表结构、段描述符、物理页分配这些可以脱离硬件验证的部分；`iretq` 进 ring3、TSS 栈切换、AHCI DMA、FAT 解析仍需真机确认。
- **AHCI 驱动已接通，但未经真机验证**：链路（PCI 定位 → ABAR 映射 → HBA 复位 → 端口初始化 → IDENTIFY → DMA 读）完整，离线只做到协议字节级校验；真机首次运行仍需确认控制器位置、ABAR 映射与端口就绪。
- **只支持 AHCI(SATA)**：PATA(IDE) 与 NVMe 未实现。
- **FAT32**：已支持写入（1.8.1），仍无 LFN 长文件名，路径仅根目录 8.3 短名；只接受 512 字节扇区。
- **重定位**：只处理 `.reloc` 里的 DIR64 / HIGHLOW / ABSOLUTE 三类；无重定位且基址不是
  `0x8000000000` 的映像会被明确拒绝（-14），不会假装装载成功。
- **DLL 不是真 DLL**：导入由 fhcrt（固定基址 `0x8050000000`）+ stub 页模拟，尚未做真正的
  模块装载（`LoadLibrary`/`GetProcAddress` 未实现）。
- 卷必须是 FAT32；遇到 GPT/NTFS/无签名的扇区会被明确拒绝挂载并打印返回码，不会把垃圾数据当作文件系统解析。
- 内核主栈固定在 0x5D000；线程栈由 PMM 逐页分配。
- 串口是唯一外部通道；新主板需要 USB 转 TTL 模块接 COM 针脚。

## 下一步

见 `docs/开发路线.md`。截至 Stage1.8.6：
- 引导链、64 位长模式、进程/线程调度、每进程独立 PML4、AHCI 读写盘、FAT32 读写、
  ring3 隔离、PE32+ 装载 + 导入回填、任意 ImageBase 重定位、用户态 CRT（fhcrt）+
  文件 I/O + 浮点格式化，全部已在 QEMU 11.2.0 实测跑通。
- 下一步优先级：
  1. 覆盖更多 DLL 符号（user32/gdi32 起步），扩大能跑的 Windows 程序面；
  2. 目录遍历（`FindFirstFile`/`FindNextFile`）与追加写；
  3. 图形界面（Stage1.9）：framebuffer + 简单窗口。

## 常见问题：能不能直接装到电脑/U 盘上

可以，但当前阶段**不建议当日常系统用**：
- 镜像 `build/fhos.img` 是裸磁盘镜像，`dd` 写到 U 盘即可从 BIOS 启动（Legacy BIOS，UEFI 需开 CSM）；
- 它目前只是**内核 + 最小用户态**：能跑圆环 3 程序、能读写 FAT32、能打印，但没有图形界面、
  没有文件管理器、没有网络，**不能替代 Windows**；
- 想验证又不想动真盘，用 QEMU 最安全（命令见上文"构建"）。