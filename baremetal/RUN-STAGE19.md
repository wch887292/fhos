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
python3 tools/verify.py           # 313 项离线静态/结构校验
make check                        # 同上（含宿主单元测试）
```

`qdesk.py` 判定条件：串口出现 `WM READY`、首帧颜色数 ≥8、光标移动有像素变化、
拖动后画面变化 >1%、`wm: drag start/end` 与 `F5/F2` 日志齐全、全程无异常。

## 6. 已知边界

- 无窗口缩放/最小化/关闭语义（右上角方块只是视觉标记）
- 无控件、无裁剪区域、无子窗口
- 8x16 字库只有 ASCII，中文显示为 `?`
- 文件系统仍是只读根目录 + 8.3 短名的 FAT32 子集
