# Fhzfhos Stage2.2d 运行说明：PE 退出回收与桌面交接

这一步验证**串行生命周期闭环**：GUI 消息 PE 运行时独占帧缓冲，按 `q`
退出后，内核回收进程并自动进入 Stage1.9 窗口桌面。PE 与 wm 的并发合成
尚未实现（那是 Stage2.2e 的硬骨头）。

## 构建

```bash
make
make build/MSG.EXE
```

## 自动化实测

```bash
make handoff-test
```

脚本流程（`tools/pe_wm_handoff_test.py`）：

1. 造盘：`gui=1`、`mouse=1`、`autorun=MSG.EXE`；
2. 等 `MSG_READY`，注入一次空格，确认色块变绿（退出前输入/绘制正常）；
3. 注入 `q`，MSG.EXE 打印 `MSG_EXIT` 并 `ExitProcess(0)`；
4. 等待串口出现：
   - `umsched: reap ... 'MSG.EXE' finished`
   - `autorun: MSG.EXE finished rc=0`
   - `boot: gui=1, entering desktop`
   - `WM READY`
5. 等 wm 首帧重绘后截图，断言原色块中心已变为桌面客户区色
   `(242,245,248)`，与 PE 绿/红高饱和色距离足够大。

截图：`build/handoff-stage22d-{pe-green,wm}.png`。

## 手动体验

`BOOT.CFG`：

```
gui=1
mouse=1
autorun=MSG.EXE
```

启动后：空格翻转色块，按 `q` 退出，随后进入内核桌面（三窗口 + 任务栏
+ 鼠标）。Kernel Log 窗口可看到回收与交接日志。

## 边界

- 仍是"PE 退出后才进桌面"的串行交接，PE 运行时 wm 不运行；
- 键盘事件为全局单队列，wm 与 PE 不同时消费；
- 尚无用户窗口对象、按窗口消息队列、`WM_PAINT` 合成与鼠标命中；
- 并发桌面（wm 循环与用户调度交织）是下一阶段，需谨慎处理调度链表
  与 wm 整屏重绘覆盖问题。

## 回归

`make msg-test`（Stage2.2c 阻塞消息）通过；`make check` 412/412。
本阶段无内核改动，仅用户态 demo、测试、构建与文档。
