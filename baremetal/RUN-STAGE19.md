# Fhzfhos Stage1.9 运行说明（图形界面与基础交互）

## 1. 这是什么

Stage1.9 在 1.8.9 的 GDI 子集之上做出了内核自己的桌面：窗口管理器、PS/2 鼠标光标、
键盘事件、系统状态面板、内核日志面板、`BOOT.CFG` 启动参数。

**注意**：这是内核态系统桌面，不是 Win32 窗口系统（`RegisterClass/CreateWindowEx/GetMessage`
还没有实现，属于后续阶段）。GUI189.EXE 这类 mingw 程序仍然只能直接画像素，不能创建窗口。

## 2. QEMU 启动

```bash
qemu-system-x86_64 -M pc -m 512 \
  -drive file=Fhzfhos-Stage1.9.img,format=raw,if=ide \
  -device ich9-ahci,id=ahci \
  -drive file=Fhzfhos-Stage1.9-data.img,if=none,id=hd1,format=raw \
  -device ide-hd,drive=hd1,bus=ahci.0 \
  -vga std
```

数据盘根目录的 `BOOT.CFG` 内容为：

```text
gui=1
mouse=1
```

`gui=1` → 自动进入桌面；把这一行删掉或写 `gui=0`，启动后停在文本控制台。

## 3. 桌面操作

| 操作 | 效果 |
|---|---|
| 鼠标移动 | 光标跟随（局部重绘，不闪屏） |
| 按住标题栏拖动 | 移动窗口并置顶 |
| 点客户区 | 窗口置顶获得焦点 |
| 点任务栏窗口按钮 | 显示并置顶该窗口 |
| `F1` / `F2` / `F3` | 显示/隐藏 状态 / 日志 / 路线 窗口 |
| `F5` | 手动整屏重绘 |
| `Tab` | 轮转焦点窗口 |
| 方向键 | 焦点窗口按 12px 步进移动 |

## 4. 文本控制台命令（未开 gui 时）

```text
help  info  mem  disk  ticks  cpu  clear  reboot
user  mp  pe [NAME]  heap  ls  cat <NAME>  write <NAME> <TEXT>
gfx     原始帧缓冲自检画面
desk    进入 Stage1.9 桌面（= gui）
wm      打印窗口管理器计数
bootargs 回显 BOOT.CFG 内容与解析结果
```

## 5. 自动化验证

```bash
python3 tools/qdesk.py            # 无头启动 + 注入鼠标/键盘 + 两张截图比对
python3 tools/persist_test.py     # 内核写盘掉电回环：两次启动中间 SIGKILL（需 QEMU）
python3 tools/pe_persist_test.py  # 真实 PE 经 fhcrt 写文件的掉电回环（需 QEMU）
python3 tools/verify.py           # 离线静态/结构校验（项数见脚本末尾输出）
make check                        # 同上（含宿主单元测试）
make persist-test                 # 等价于 persist_test.py（需 qemu-system-x86_64）
make pe-persist-test              # PERSIST.EXE：fhcrt stdio 写文件掉电回环
make w32-persist-test             # W32FILE.EXE：Win32 CreateFile/WriteFile 掉电回环
make fsbound-test                 # FSBIG.EXE：多簇/跨簇追加/覆盖收缩掉电边界
```

`qdesk.py` 判定条件：串口出现 `WM READY`、首帧颜色数 ≥8、光标移动有像素变化、
拖动后画面变化 >1%、`wm: drag start/end` 与 `F5/F2` 日志齐全、全程无异常。

`persist_test.py` 会生成带 `persist=1` 的测试数据盘：首次启动由内核自检
写入并追加 `PTEST.TXT`、即时回读，随后直接 `SIGKILL` QEMU 模拟掉电；
第二次启动校验数据仍在（串口 `PERSIST WRITE_OK` / `PERSIST REBOOT_OK`），
并在宿主侧复核镜像字节。该测试依赖真实 AHCI/FLUSH，不进默认 `make check`。

`pe_persist_test.py` 验证的是**用户态真实 PE** 链路：数据盘放入
`PERSIST.EXE` 与 `BOOT.CFG`（`gui=0`、`autorun=PERSIST.EXE`），内核开机
自动运行该 PE；PE 经 fhcrt 的 `fopen("w"/"a")/fwrite/fclose` 走
`SYS_FILE_WRITEOUT(49)`/`SYS_FILE_APPEND(50)` 写 `PETEST.TXT`，即时读回
打印 `PE_WRITE_OK`，脚本随即 SIGKILL；第二次启动同一 PE 走只读分支打印
`PE_REBOOT_OK`，宿主再复核镜像字节。`autorun=NAME.EXE` 是通用开机自启
钩子，正常数据盘不配置即不触发。

`fsbound_test.py`（`make fsbound-test`）专压 FAT32 多簇边界：`FSBIG.EXE`
先整簇写 4096B、再跨簇追加 1500B（共 5596B，末尾带魔串），并把
`SHRINK.TXT` 从 3000B 覆盖成很短内容验证目录 `size` 收缩与旧链回收；
首次 `FS_WRITE_OK` 后 SIGKILL，重启只读复核出 `FS_REBOOT_OK`。

## 6. 已知边界

- 无窗口缩放/最小化/关闭语义（右上角方块只是视觉标记）
- 无控件、无裁剪区域、无子窗口
- 8x16 字库只有 ASCII，中文显示为 `?`
- 文件系统为根目录单层 8.3 短名 FAT32；已支持新建/覆盖/真追加写与
  `FLUSH CACHE EXT`，掉电持久性由 `persist_test.py`（内核自检）、
  `pe_persist_test.py`（真实 PE/fhcrt stdio 与 Win32 句柄）和
  `fsbound_test.py`（多簇/追加/覆盖收缩边界）三重守护；
  用户态写为"内存攒批、`fclose` 整文件落盘"模型，写流仅支持回到开头，
  暂不支持随机定位写；暂不支持子目录路径、长文件名、删除与重命名
- Win32 文件 API 由 fhcrt 在用户态承接：`CreateFileA/WriteFile/ReadFile/
  CloseHandle` 把文件句柄复用为 `FFILE` 缓冲，`CloseHandle` 时整文件落盘；
  标准输出/Find 等内核小句柄与文件句柄按魔数分流。已存在文件仅支持截断
  覆盖（`CREATE_ALWAYS`）或追加扩展（`OPEN_ALWAYS`），不支持随机定位改写
