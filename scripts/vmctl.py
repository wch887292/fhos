#!/usr/bin/env python3
# 公司：晋江市虹启智信息咨询工作室
# 中心：飞扬研发中心
# 负责人：吴赐虹
"""Hyper-V vmconnect 窗口截图 + 键盘注入工具（ctypes 直调 Win32 API）"""
import ctypes
import ctypes.wintypes as w
import sys
import time

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
user32.SetProcessDPIAware()

WM_KEYDOWN, WM_KEYUP = 0x0100, 0x0101
VK_RETURN, VK_ESCAPE, VK_TAB = 0x0D, 0x1B, 0x09


def find_window(title_sub):
    """按标题模糊查找窗口"""
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, w.HWND, w.LPARAM)
    def cb(hwnd, lparam):
        if not user32.IsWindowVisible(hwnd):
            return True
        n = user32.GetWindowTextLengthW(hwnd)
        if n == 0:
            return True
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        if title_sub.lower() in buf.value.lower():
            found.append((hwnd, buf.value))
        return True

    user32.EnumWindows(cb, 0)
    return found


def focus(hwnd):
    user32.ShowWindow(hwnd, 9)          # SW_RESTORE
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.3)


def send_key(hwnd, vk, shift=False):
    focus(hwnd)
    if shift:
        user32.keybd_event(0x10, 0, 0, 0)
    user32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.05)
    user32.keybd_event(vk, 0, 2, 0)
    if shift:
        user32.keybd_event(0x10, 0, 2, 0)
    time.sleep(0.25)


def send_text(hwnd, text):
    focus(hwnd)
    for ch in text:
        vk = user32.VkKeyScanW(ord(ch))
        if vk == -1:
            continue
        shift = (vk >> 8) & 1
        vk = vk & 0xFF
        if shift:
            user32.keybd_event(0x10, 0, 0, 0)
        user32.keybd_event(vk, 0, 0, 0)
        time.sleep(0.02)
        user32.keybd_event(vk, 0, 2, 0)
        if shift:
            user32.keybd_event(0x10, 0, 2, 0)
        time.sleep(0.04)


def screenshot(hwnd, path, use_desktop=False):
    """抓窗口内容：use_desktop=False 用 PrintWindow；True 用桌面 DC（抓前台窗口区域，兼容 DirectX 渲染）"""
    rect = w.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    width, height = rect.right - rect.left, rect.bottom - rect.top
    if width <= 0 or height <= 0:
        print("窗口尺寸异常")
        return False

    if use_desktop:
        focus(hwnd)
        time.sleep(0.5)
        hdc = user32.GetDC(0)  # 桌面 DC，抓屏幕上窗口矩形区域
    else:
        hdc = user32.GetWindowDC(hwnd)
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, width, height)
    gdi32.SelectObject(mdc, bmp)
    if not use_desktop:
        # 2 = PW_RENDERFULLCONTENT
        user32.PrintWindow(hwnd, mdc, 2)
    else:
        # BitBlt 桌面 DC：SRCCOPY
        gdi32.BitBlt(mdc, 0, 0, width, height, hdc, rect.left, rect.top, 0x00CC0020)

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [("biSize", w.DWORD), ("biWidth", ctypes.c_long),
                    ("biHeight", ctypes.c_long), ("biPlanes", w.WORD),
                    ("biBitCount", w.WORD), ("biCompression", w.DWORD),
                    ("biSizeImage", w.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                    ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", w.DWORD),
                    ("biClrImportant", w.DWORD)]

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.biWidth = width
    bi.biHeight = -height
    bi.biPlanes = 1
    bi.biBitCount = 32
    bi.biCompression = 0

    buf = ctypes.create_string_buffer(width * height * 4)
    gdi32.GetDIBits(mdc, bmp, 0, height, buf, ctypes.byref(bi), 0)
    # PNG 编码用 stdlib zlib + struct 手写
    import zlib, struct
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw += buf[y * stride:(y + 1) * stride]

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 6))
    png += chunk(b"IEND", b"")

    with open(path, "wb") as f:
        f.write(png)

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(0 if use_desktop else hwnd, hdc)
    print(f"截图已保存: {path} ({width}x{height})")
    return True


def main():
    action = sys.argv[1] if len(sys.argv) > 1 else "shot"
    title = sys.argv[2] if len(sys.argv) > 2 else "fhos"
    arg = sys.argv[3] if len(sys.argv) > 3 else None

    wins = find_window(title)
    if not wins:
        print(f"未找到标题含 '{title}' 的窗口")
        wins = find_window("虚拟机连接")
        if not wins:
            print("也没有找到虚拟机连接窗口")
            return 1
    hwnd, name = wins[0]
    print(f"目标窗口: {name} (hwnd={hwnd})")

    if action == "shot":
        out = arg or "C:/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/vm-screen.png"
        screenshot(hwnd, out, use_desktop=False)
    elif action == "shotd":
        out = arg or "C:/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/vm-screen.png"
        screenshot(hwnd, out, use_desktop=True)
    elif action == "enter":
        send_key(hwnd, VK_RETURN)
        print("已发送 ENTER")
    elif action == "esc":
        send_key(hwnd, VK_ESCAPE)
        print("已发送 ESC")
    elif action == "tab":
        send_key(hwnd, VK_TAB)
        print("已发送 TAB")
    elif action == "type":
        send_text(hwnd, arg or "")
        print(f"已输入: {arg}")
    elif action == "shot+enter":
        out = arg or "C:/Users/Administrator/WorkBuddy/2026-10-21-19-37-22/vm-screen.png"
        screenshot(hwnd, out)
        send_key(hwnd, VK_RETURN)
        print("截图+ENTER 已完成")
    return 0


if __name__ == "__main__":
    sys.exit(main())
