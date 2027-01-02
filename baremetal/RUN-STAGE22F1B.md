# Fhzfhos Stage2.2f1b 运行说明：PE GDI 重定向进窗口表面

Stage2.2f1a 打通了"离屏表面 → 合成 blit"的像素通路，但表面内容是内核
demo 画的。f1b 把真实 PE 的 GDI 绘制接进窗口表面：PE 不再直写物理帧缓冲，
而是画到按进程绑定的客户区 `surf`，每次 `ReleaseDC`（一帧结束）由合成器
统一加标题栏/外框贴到已经画好的 wm 桌面之上。

本步仍是**单 PE 前台串行模型**：`autorun` PE 运行期间 wm 不轮询输入，
键盘仍全部给该 PE；PE 退出回收后 `wm_init()` 整屏重绘并进入交互桌面
（与 Stage2.2d 的交接一致）。并发交织、焦点路由、鼠标命中是 f1c。

## 新增/改动

- `kernel64/wincomp.h/.c`（新）：窗口合成器。
  - 固定几何：屏幕窗口 (232,118)，1px 外框 + 30px 标题栏 + 560×360 客户区。
  - `wincomp_surface(pid)` 懒分配一块 2MB 物理页建客户区 `surf`，底色
    `#F2F5F8`；`wincomp_present(pid,title)` 画外框/标题栏（标题取进程名）
    并用 `gfx_blit_pixels` 贴客户区；`wincomp_release(pid)` 在进程回收时
    释放物理页。
- `kernel64/syscall.c`：
  - `FillRect`/`TextOutA` 在窗口模式下画到当前 pid 的 `surf`（客户区相对
    坐标，自动裁剪），否则保持原直写帧缓冲路径。
  - `ReleaseDC` 触发一次 `wincomp_present`（现有 PE 都是 GetDC→绘制→
    ReleaseDC 一帧一次，无需新的 present 系统调用）。
  - `sys_gdi_reset(pid)` 回收表面；新增 `sys_gdi_set_window_mode(on)`。
  - 统一文字透明哨兵：`surf` 与 gfx 都用 `0x80000000`
    （`SURF_TRANSPARENT == GFX_TRANSPARENT`），修掉 f1a 里 surf 误判
    `0xFF000000` 的不一致。
- `kernel64/kmain64.c`：BOOT.CFG `pewindow=1` 且 `gui=1` 时，在 autorun
  前先 `wm_init()` 画出真桌面，再打开窗口重定向；PE 结束后关闭，随后原有
  `wm_init();wm_run()` 整屏接管。开关默认关，旧自动化行为不变。
- `user/wnd_demo.c` → `WND.EXE`（新）：坐标全部相对客户区，**不**自画
  桌面/外框/标题；空格切换红/绿色块并打印 `WND_KEY_OK`，q 打印
  `WND_EXIT` 退出。
- `tools/wnd_comp_test.py` + `make wnd-test`（新）：等 `WND_READY` 后
  采样标题蓝、客户底色、红块、外框、底部任务栏；注入空格等 `WND_KEY_OK`
  后断言色块变绿且任务栏仍在；注入 q 等 `finished rc=0` 验证回收。
- `tools/verify.py`：新增 `check_stage22f1b` 7 条；同步更新 S1.8.9 两条
  旧断言为"gfx/surf 双路径"。`make check` **441/441**。

## 复现

```bash
make
make wnd-test       # 期望 PASS，截图 build/wnd-stage22f1b.png
make check          # 441/441
make handoff-test   # 回归：默认（pewindow 关）PE 直写 + 退出 -> wm 接管
make edit-test      # 回归：键盘/文本框
```

测试数据盘 `BOOT.CFG`：

```
gui=1
mouse=0
pewindow=1
autorun=WND.EXE
```

数据盘根目录放 `WND.EXE`（8.3 大写名）。

## 关键设计/坑

- **为什么挂在 ReleaseDC 呈现**：f1b 不引入新的"提交帧"系统调用。现有
  PE 每帧恰好 GetDC 一次、ReleaseDC 一次，ReleaseDC 就是天然的帧边界；
  整窗 blit 约 806KB，只在状态变化重绘时发生（GetMessage 阻塞期间不刷），
  QEMU 下开销可接受。
- **坐标空间切换**：重定向后 PE 传的是客户区坐标 (0..560, 0..360)，不是
  全屏坐标；标题栏/外框由合成器负责，因此新写了坐标可控的 `WND.EXE`，
  没有直接复用按全屏布局的 MSG/EDIT。
- **生命周期**：表面是内核物理页，不属于 PE 用户地址空间；在
  `sys_gdi_reset(pid)`（umsched 回收路径）释放，`wincomp_release` 按
  pid 匹配且释放后置空，重复调用/开关关闭都不会 double free。
- **不影响旧测试**：`pewindow` 默认 0。input/msg/handoff/edit/gui/fsbound
  等仍走全屏直写路径与固定 BOOT.CFG，无需改坐标。

## 边界与下一步（f1c/f2）

- 仍是单 PE 前台串行：PE 阻塞在 `INPUT_WAIT` 时 wm 不运行，不能拖动/
  切换窗口，也没有多 PE 同屏；键盘只有一个全局队列，尚无焦点分流。
- 标题固定取进程名，没有 `WM_PAINT`/脏矩形/局部刷新，也没有窗口缩放、
  命中测试与 z-order 交互。
- f1c：wm 与 `umsched` 调度交织、输入焦点与鼠标命中/拖动、多窗口表面
  与 z-order；f2：PE 挂起与唤醒、`WM_PAINT`/脏矩形、完整
  `RegisterClass/CreateWindowEx/DispatchMessage/WndProc`。
