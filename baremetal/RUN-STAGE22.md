# Fhzfhos Stage2.2a 实机运行说明（GUI PE 绘制）

这一步让真实 Windows PE 程序在 Fhzfhos 图形模式下画出自己的窗口。

## 一键复现

```bash
cd baremetal
make                 # 系统盘/内核/fhcrt
make build/GUI.EXE   # GUI 验收 PE（链接 gdi32/user32）
make gui-test        # QEMU 启动 + 截图 + 五点像素校验
```

成功时输出：

```
[gui-test] PE 报告绘制完成，连接 monitor 截图…
[gui-test]   desktop   ... OK
[gui-test]   titlebar  ... OK
[gui-test]   client    ... OK
[gui-test]   red-block ... OK
[gui-test]   green-block ... OK
PASS GUI PE framebuffer render + screendump verification
```

截图保存在 `build/gui-stage22.png`。

## 它是怎么画出来的

- BOOT.CFG：`gui=1`、`mouse=0`、`autorun=GUI.EXE`。
- 内核在跑 autorun 前先 `gfx_init()` 切到 1024×768×32 图形模式
  （GDI 系统调用本身不做懒 modeset）。
- `GUI.EXE` 调用 `GetDC / CreateSolidBrush / FillRect / SetTextColor /
  SetBkMode / TextOutA`，这些 `user32.dll`/`gdi32.dll` 导入由内核
  **stub page** 承接，进入 57-64 号 GDI 系统调用，最终写线性帧缓冲。
- 画完打印 `GUI_DRAW_OK` 并 `Sleep` 保活；测试脚本截图后结束虚拟机。

## 校验坐标（与 user/gui_demo.c 布局对应）

| 采样点 | 坐标 | 期望 RGB |
|--------|------|----------|
| 桌面 | (20,20) | (58,110,165) |
| 标题栏 | (430,167) | (20,60,120) |
| 客户区 | (532,272) | (245,245,245) |
| 红块 | (287,325) | (200,40,40) |
| 绿块 | (371,325) | (40,160,70) |

脚本用单通道容差 48 比较；颜色是 Windows `COLORREF(0x00BBGGRR)`，
内核 `colorref_to_rgb` 转成帧缓冲字节序。

## 当前边界（Stage2.2b 待做）

- GUI PE 目前**独占帧缓冲**，还没和 Stage1.9 内核桌面做窗口合成；
- 没有 `RegisterClass/CreateWindowEx/GetMessage/DispatchMessage` 消息循环，
  也没有鼠标/键盘消息投递；PE 靠 Sleep 保活；
- 下一步：桌面事件循环与用户进程调度交织、用户窗口对象与消息队列，
  再把 Win32 窗口 API 接到同一套合成上。
