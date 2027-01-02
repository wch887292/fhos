# Fhzfhos Stage2.2e 运行说明：完整键盘消息 + 可编辑文本框

## 本阶段做了什么

在 Stage2.2c 的 `GetMessageA` 阻塞消息循环之上，把键盘补到"能做真实文本输入"
的程度，并新增一个可打字、可移动光标、可提交的 EDIT.EXE。

1. 内核识别 PS/2 set-1 的 `0xE0` 扩展前缀，`struct kbd_event` 增加 `ext`，
   73/74 号消息 `flags` bit3 透传。
2. 修正扩展键翻译：方向/Delete 等键的低位扫描码（0x47–0x53）在普通键位表里
   是小键盘数字，带 E0 时不再翻译成字符，改由 fhcrt 映射成 `VK_LEFT` 等。
3. fhcrt 新增 `fhos_vk()`：方向键、Delete/Home/End/PgUp/PgDn、回车、退格、
   Tab、Esc、空格、字母数字；`WM_KEYDOWN/UP` 的 `wParam` 用标准 VK，
   `lParam` 按 Win32 布局放扫描码/扩展位/修饰键。
4. fhcrt 导出 `memmove`（编辑缓冲重叠移位需要；volatile 实现避免自递归），
   导出符号 87 → 88。
5. EDIT.EXE：单行编辑框，支持光标处插入、Backspace、Delete、左右/Home/End、
   回车提交（串口打印 `EDIT_RESULT:<文本>`）、Esc 退出。

## 一键复现

```bash
make
make edit-test     # 自动化：注入按键并校验提交文本
```

自动化序列：

- `a b c Backspace d Enter` → 串口出现 `EDIT_RESULT:abd`
- `a c Left b Enter`        → 串口出现 `EDIT_RESULT:abc`（验证 E0 左方向键）
- `Esc`                     → `EDIT_EXIT`

回归：

```bash
make input-test    # Stage2.2b
make msg-test      # Stage2.2c
make handoff-test  # Stage2.2d
make check         # 422/422
```

## 手动 QEMU

数据盘 `BOOT.CFG`：

```
gui=1
mouse=0
autorun=EDIT.EXE
```

QEMU 监视器按键名：字母直接发（`sendkey a`），退格 `backspace`，
回车 `ret`，方向 `left/right/up/down`，Esc `esc`。

## 关键坑

- **E0 方向键被当成小键盘数字**：set-1 扫描码同一低位在有无 E0 前缀时含义不同，
  必须在翻译字符前按扩展簇区分，否则消息层只会产生 `WM_CHAR '4'`。
- **回车内核映射是 `\n` 不是 `\r`**：EDIT.EXE 两者都接受。
- **freestanding PE 的 memmove**：`-O2` 会把插入/删除的内存移位循环识别成
  `memmove`，fhcrt 必须真正导出该符号，否则 PE 装载报
  `UNRESOLVED import msvcrt.dll!memmove`。

## 边界

仍是 autorun PE 独占键盘、退出后才由内核 WM 接管的串行模型；WM 与 PE 并发
调度合成、按焦点分流消息、鼠标命中与 `WM_PAINT` 局部重绘留待 Stage2.2f。
