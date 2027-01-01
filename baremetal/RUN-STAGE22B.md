# Fhzfhos Stage2.2b 运行说明：用户态键盘输入消息

本阶段让真实 PE 能收到键盘事件并改变画面，是 Win32 消息循环之前的
输入闭环第一切片。

## 构建

```bash
make            # 内核 + 系统盘 build/fhos.img
make build/INPUT.EXE
```

## 自动化实测（无需人工按键）

```bash
make input-test
```

脚本会：

1. 造数据盘：`gui=1`、`mouse=0`、`autorun=INPUT.EXE`，放入 INPUT.EXE；
2. 无头启动 QEMU，等待串口 `INPUT_READY`；
3. 经 QEMU monitor 执行 `sendkey spc` 注入空格；
4. 校验串口 `INPUT_KEY_OK` 次数，并对状态色块中心截图采样：
   初始红 `(200,40,40)` → 第一次空格绿 `(40,160,70)` → 第二次空格回红；
5. 截图存 `build/input-stage22b-{0,1,2}.png`。

## 手动体验

把 `BOOT.CFG` 设为：

```
gui=1
mouse=0
autorun=INPUT.EXE
```

启动后在 QEMU 窗口按空格，色块会在红/绿之间翻转，计数递增。

## 系统调用 ABI

- 号：`73 SYS_INPUT_POLL`（int80 / syscall 均可，前两参 rdi=缓冲、rsi=长度）。
- 缓冲为 24 字节定长结构：

```c
struct fhos_input_msg {
    u32 type;   /* 1=按下 2=松开 */
    u32 key;    /* 可打印 ASCII；功能键为 0 */
    u32 sc;     /* set-1 扫描码 */
    u32 flags;  /* bit0 shift / bit1 ctrl / bit2 alt */
    s32 x, y;   /* 预留鼠标 */
};
```

- 返回：`1` 取到一个事件；`0` 键盘队列空；`(u64)-1` 参数或地址错误。

## 边界

当前是原始事件轮询，不是完整 Win32 消息循环：尚无窗口句柄/WndProc、
`GetMessage/DispatchMessage`、鼠标命中与桌面多窗口合成。这些在后续
Stage2.2c 处理（需先解决内核桌面循环与用户 PE 调度的交织）。

## 回归

- `make gui-test`：Stage2.2a 五点像素校验仍通过。
- `make fsops-test`：Stage2.1 文件 PE 掉电回环仍通过。
- `make check`：399/399。
