# Fhzfhos Stage2.2f1 运行说明：离屏表面 + 桌面合成

Stage2.2f 要做 wm 桌面与多个 PE 窗口同屏合成。这是第一小步（f1a），
只打通"内存表面 → 合成 blit → 与内核桌面同屏"的像素通路，**尚未**把 PE
的 GDI 调用重定向到该表面，也未做并发调度与输入焦点（见文末边界）。

## 新增内容

- `kernel64/surf.h/.c`：纯内存像素表面 `struct surf {px,w,h,pitch4}`，
  提供 `surf_clear/pixel/fill_rect/frame_rect/char/text` 与
  `surf_blit/surf_blit_rect`（源/目标双向裁剪、按行拷贝）。像素格式与 gfx
  一致（32bpp RGBX）。
- `gfx_blit_pixels()`：把内存表面合成到物理帧缓冲，目标写用 volatile，
  避免 MMIO 存储被编译器优化。
- `kmain64.c`：BOOT.CFG `surfdemo=1` 时，`gfx_init` 后进入
  `run_surf_demo()`——`wm_init()` 先画真桌面（三窗 + 任务栏），再从一块
  2MB 物理页建立 600×360 离屏表面，画标题/文字/红绿块，blit 到
  (212,140) 并描边，打印 `SURF_DEMO_READY` 后静态呈现。
- `tools/surf_comp_test.py` + `make surf-test`：等 READY 后截图，采样
  标题蓝、客户区白、红块、绿块、底部任务栏五个点（容差 48）。

## 复现

```bash
make
make surf-test     # 期望 PASS，截图 build/surf-stage22f1.png
make check         # 428/428
make handoff-test  # 回归：PE 退出 -> 回收 -> wm 接管
```

测试数据盘 `BOOT.CFG`：

```
gui=1
mouse=0
surfdemo=1
```

## 关键设计/坑

- **为什么先做离屏表面**：现有 gfx 图元只能直写帧缓冲，wm 又整屏重绘，
  两者并发必然互相覆盖。多窗合成必须先有"每个窗口自己的像素缓冲 + 合成器
  统一贴屏"，本步验证这条通路和裁剪/跨度（pitch）处理。
- **表面内存用 `pmm_alloc_2m()`**：600×360×4 ≈ 844KB，一块 2MB 物理连续，
  内核身份映射下可直接按物理地址访问；不依赖内核堆是否有大块连续分配。
- **帧缓冲输出保留 volatile**：合成源是普通内存，但目标是 MMIO，不能复用
  可能被优化成批量/消除写的普通内存拷贝循环。

## 边界与下一步

- 表面内容目前由内核 demo 绘制，不是 PE 实时窗口；无交互、无调度并发。
- f1b：把 `nt_gdi_*` 按当前进程绑定的窗口 `surf` 重定向（坐标偏移+裁剪），
  合成器周期贴屏；f1c：wm 与 `umsched` 交织、键盘焦点路由、鼠标命中；
  f2：挂起/切回、`WM_PAINT`、脏矩形与窗口生命周期，最后接
  `CreateWindowEx/DispatchMessage/WndProc`。
