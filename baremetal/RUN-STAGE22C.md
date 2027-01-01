# Fhzfhos Stage2.2c 运行说明：阻塞消息等待与 GetMessageA

在 Stage2.2b 的原始轮询之上，这一步提供"无消息时阻塞、按键唤醒"的
内核等待，以及 Win32 形态的 `GetMessageA/PeekMessageA`。

## 构建

```bash
make
make build/MSG.EXE
```

## 自动化实测

```bash
make msg-test
```

脚本流程：

1. 造盘：`gui=1`、`mouse=0`、`autorun=MSG.EXE`；
2. MSG.EXE 排空残留键后打印 `MSG_READY`，阻塞在 `GetMessageA`；
3. 脚本**故意等 1.5 秒**并确认期间没有 `MSG_KEY_OK`；
4. `sendkey spc` 注入空格，PE 被唤醒，色块红→绿，打印 `MSG_KEY_OK`；
5. 再发一次，绿→红；三次像素采样 + 串口计数 2 次。

截图：`build/msg-stage22c-{0,1,2}.png`。

## 系统调用

### 73 `SYS_INPUT_POLL(buf, size)`

非阻塞取一个事件：`1` 有事件 / `0` 空 / `-1` 参数错。

### 74 `SYS_INPUT_WAIT(buf, size, timeout_ms)`

- `timeout_ms=0`：等价非阻塞；
- 否则以 10ms 粒度睡眠等待，取到事件返回 `1`，超时返回 `0`；
- 单次超时钳制 60s；错误返回 `-1`。

消息体与 Stage2.2b 相同（24 字节）：

```c
struct fhos_input_msg {
    u32 type;   /* 1=按下 2=松开 */
    u32 key;    /* 可打印 ASCII */
    u32 sc;     /* set-1 扫描码 */
    u32 flags;  /* bit0 shift / bit1 ctrl / bit2 alt */
    int x, y;
};
```

## 用户态 API（fhcrt 导出）

```c
typedef struct {
    void *hwnd; u32 message; u32 _pad;
    u64 wParam; i64 lParam; u32 time;
    struct { long x, y; } pt;
} MSG;

int GetMessageA(MSG *, void *hwnd, u32 minf, u32 maxf); /* 阻塞直到一条 */
int PeekMessageA(MSG *, void *hwnd, u32 minf, u32 maxf, u32 remove);
```

消息翻译（简化）：

- 可打印键按下 → `WM_CHAR`，`wParam` 为字符码；
- 功能键按下 → `WM_KEYDOWN`（`wParam` 暂为扫描码，非标准 VK）；
- 松开 → `WM_KEYUP`；
- `lParam` 低字节为扫描码，高位为 shift/ctrl/alt。

## 已知边界

- `hwnd` 恒为 0，无窗口句柄/WndProc/`DispatchMessage`；
- `PeekMessageA` 仅支持 `PM_REMOVE`，不支持 `PM_NOREMOVE`；
- 没有 `WM_QUIT`、没有 `TranslateMessage` 合成、没有鼠标消息与窗口命中；
- 未与内核桌面（wm）合成。多窗口与调度/重绘交织是 Stage2.2d 的硬骨头。

## 回归

`make input-test`、`make gui-test`、`make fsops-test` 均应通过。
