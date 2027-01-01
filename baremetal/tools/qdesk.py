#!/usr/bin/env python3
"""Fhzfhos Stage1.9 桌面自动化验证（QEMU 无头 + monitor 注入输入 + screendump）

用法:
  python3 tools/qdesk.py [--img build/fhos.img] [--data build/desk-data.img]
                        [--out /tmp/wm] [--noinput]

检查项:
  1. 串口出现 "WM READY" 与 "wm: desktop up 1024x768"
  2. 首帧截图颜色数 >= 8（不是黑屏/纯色）
  3. 鼠标移动后光标位置变化（局部像素差异）
  4. 标题栏拖动后窗口位置变化（大面积像素差异 + 串口 drag start/end）
  5. F5 按键产生 wm: 事件日志
  6. 全程无 USER FAULT / UNRESOLVED / panic
"""
import argparse
import os
import re
import shutil
import socket
import subprocess
import sys
import time

QEMU = "/usr/bin/qemu-system-x86_64"
SHM = "/dev/shm"


def log(*a):
    print("[qdesk]", *a, flush=True)


def kill_stale():
    subprocess.run(["pkill", "-x", "qemu-system-x86"], check=False)
    time.sleep(0.4)


class Mon:
    def __init__(self, path, timeout=10):
        self.path = path
        self.sock = None
        end = time.time() + timeout
        while time.time() < end:
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.settimeout(3)
                s.connect(path)
                s.recv(65536)
                self.sock = s
                return
            except Exception:
                time.sleep(0.2)
        raise RuntimeError("monitor connect failed: %s" % path)

    def cmd(self, c):
        self.sock.sendall((c + "\n").encode())
        time.sleep(0.25)
        try:
            return self.sock.recv(65536).decode(errors="ignore")
        except Exception:
            return ""

    def move(self, dx, dy, step=80, pause=0.05):
        """PS/2 单包位移上限 ±127，大位移必须拆步，否则 QEMU 直接丢弃"""
        while dx or dy:
            sx = max(-step, min(step, dx))
            sy = max(-step, min(step, dy))
            self.cmd("mouse_move %d %d" % (sx, sy))
            dx -= sx
            dy -= sy
            time.sleep(pause)

    def screendump(self, path):
        self.cmd("screendump %s" % path)
        end = time.time() + 8
        while time.time() < end:
            if os.path.exists(path) and os.path.getsize(path) > 1000:
                time.sleep(0.15)
                return True
            time.sleep(0.2)
        return False


def move(mon, dx, dy, step=80, pause=0.06):
    """PS/2 单包位移上限 ±127，大位移必须拆成多步，否则 QEMU 直接截断丢量"""
    while dx or dy:
        sx = max(-step, min(step, dx))
        sy = max(-step, min(step, dy))
        mon.cmd("mouse_move %d %d" % (sx, sy))
        dx -= sx
        dy -= sy
        time.sleep(pause)


def serial_text(path):
    if not os.path.exists(path):
        return ""
    with open(path, "rb") as f:
        return f.read().decode(errors="ignore")


def clicks(txt):
    return [(int(a), int(b), int(c)) for a, b, c
            in re.findall(r"wm: click at \((-?\d+),(-?\d+)\) hit=(-?\d+)", txt)]


def do_click(mon, serial, timeout=6.0):
    """点一下左键，返回 WM 记录的落点 (x,y,hit)，用于反馈式定位"""
    n0 = len(clicks(serial_text(serial)))
    mon.cmd("mouse_button 1")
    time.sleep(0.25)
    mon.cmd("mouse_button 0")
    end = time.time() + timeout
    while time.time() < end:
        got = clicks(serial_text(serial))
        if len(got) > n0:
            return got[-1]
        time.sleep(0.15)
    return None


def ppm_stats(path):
    """返回 (width,height,unique_colors)"""
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    if parts[0] != b"P6":
        raise RuntimeError("not P6 ppm")
    idx = 1
    vals = []
    while len(vals) < 2:
        line = parts[idx]
        idx += 1
        if line.startswith(b"#"):
            continue
        vals.extend([int(x) for x in line.split()])
    w, h = vals[0], vals[1]
    body = parts[3] if len(parts) > 3 else b""
    colors = set()
    step = max(1, (w * h) // 20000)
    for i in range(0, w * h, step):
        o = i * 3
        if o + 2 >= len(body):
            break
        colors.add(body[o:o + 3])
    return w, h, len(colors)


def diff_ratio(a, b):
    """两帧不同像素比例（按 RGB 采样）"""
    with open(a, "rb") as f:
        da = f.read()
    with open(b, "rb") as f:
        db = f.read()
    pa = da.split(b"\n", 3)[3]
    pb = db.split(b"\n", 3)[3]
    n = min(len(pa), len(pb)) // 3
    step = max(1, n // 40000)
    total = 0
    diff = 0
    for i in range(0, n, step):
        o = i * 3
        total += 1
        if pa[o:o + 3] != pb[o:o + 3]:
            diff += 1
    return (diff / total) if total else 0.0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--data", default="build/desk-data.img")
    ap.add_argument("--out", default="/tmp/wm")
    ap.add_argument("--noinput", action="store_true")
    ap.add_argument("--wait", type=int, default=90)
    a = ap.parse_args()

    os.makedirs(a.out, exist_ok=True)
    serial = os.path.join(a.out, "serial.log")
    sock = os.path.join(a.out, "mon.sock")
    for p in (serial, sock):
        if os.path.exists(p):
            os.remove(p)

    kill_stale()
    sysimg = os.path.join(SHM, "fhzf_sys.img")
    datimg = os.path.join(SHM, "fhzf_data.img")
    shutil.copyfile(a.img, sysimg)
    shutil.copyfile(a.data, datimg)

    cmd = [
        QEMU, "-M", "pc", "-m", "512",
        "-drive", "file=%s,format=raw,if=ide" % sysimg,
        "-device", "ich9-ahci,id=ahci",
        "-drive", "file=%s,if=none,id=hd1,format=raw" % datimg,
        "-device", "ide-hd,drive=hd1,bus=ahci.0",
        "-serial", "file:%s" % serial,
        "-monitor", "unix:%s,server,nowait" % sock,
        "-display", "none", "-no-reboot", "-no-shutdown",
        "-vga", "std",
    ]
    log("launching qemu")
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)

    ok = True
    reason = []

    # 1. 等 WM READY
    deadline = time.time() + a.wait
    txt = ""
    while time.time() < deadline:
        if os.path.exists(serial):
            txt = open(serial, "rb").read().decode(errors="ignore")
            if "WM READY" in txt:
                break
        if proc.poll() is not None:
            break
        time.sleep(0.4)

    if "WM READY" not in txt:
        ok = False
        reason.append("no WM READY in serial log")
        log("serial tail:\n" + txt[-1500:])
        proc.kill()
        return 1

    log("WM READY seen")
    mon = Mon(sock)
    time.sleep(1.0)

    # 2. 首帧截图
    s1 = os.path.join(a.out, "shot1.ppm")
    if not mon.screendump(s1):
        ok = False
        reason.append("screendump1 failed")
    w, h, colors = ppm_stats(s1)
    log("shot1 %dx%d colors=%d" % (w, h, colors))
    if colors < 8:
        ok = False
        reason.append("shot1 too few colors (%d)" % colors)

    if not a.noinput:
        # 3. 鼠标移动
        mon.move(-300, -200)
        time.sleep(0.5)
        s2 = os.path.join(a.out, "shot2.ppm")
        mon.screendump(s2)
        d2 = diff_ratio(s1, s2)
        log("shot2 diff vs shot1 = %.4f%%" % (d2 * 100))
        if d2 <= 0.00002:
            ok = False
            reason.append("cursor move produced no pixel change")

        # 4. 反馈式定位到状态窗口标题栏，再拖动
        target = (110, 72)
        pos = do_click(mon, serial)
        if pos is None:
            ok = False
            reason.append("probe click produced no wm log")
        else:
            log("probe click at %s" % (pos,))
            for attempt in range(3):
                dx = target[0] - pos[0]
                dy = target[1] - pos[1]
                if abs(dx) <= 12 and abs(dy) <= 12:
                    break
                mon.move(dx, dy)
                time.sleep(0.4)
                pos = do_click(mon, serial)
                if pos is None:
                    break
                log("calibrated click %d at %s" % (attempt + 1, (pos,)))

            if pos is not None:
                log("cursor at %s, target %s" % (pos, target))
                mon.cmd("mouse_button 1")
                time.sleep(0.4)
                for _ in range(8):
                    mon.cmd("mouse_move 20 14")
                    time.sleep(0.16)
                time.sleep(0.3)
                mon.cmd("mouse_button 0")
                time.sleep(1.0)

                s3 = os.path.join(a.out, "shot3.ppm")
                mon.screendump(s3)
                d3 = diff_ratio(s1, s3)
                log("shot3 diff vs shot1 = %.4f%%" % (d3 * 100))
                if d3 < 0.01:
                    ok = False
                    reason.append("window drag produced no visible move (%.4f)" % d3)

        # 5. 键盘事件
        mon.cmd("sendkey f5")
        time.sleep(0.5)
        mon.cmd("sendkey f2")
        time.sleep(0.5)
        mon.cmd("sendkey f2")
        time.sleep(0.6)
        mon.cmd("sendkey tab")
        time.sleep(0.4)
        mon.screendump(os.path.join(a.out, "shot4.ppm"))

    time.sleep(0.4)
    txt = open(serial, "rb").read().decode(errors="ignore")

    for token, label in (("wm: desktop up", "desktop log"),
                         ("WM READY", "ready log")):
        if token not in txt:
            ok = False
            reason.append("missing '%s'" % token)

    if not a.noinput:
        for token in ("wm: drag start", "wm: drag end", "wm: F5 manual redraw"):
            if token not in txt:
                ok = False
                reason.append("missing '%s'" % token)

    for bad in ("USER FAULT", "UNRESOLVED import", "panic", "triple fault"):
        if bad in txt:
            ok = False
            reason.append("found '%s'" % bad)

    proc.kill()
    time.sleep(0.3)
    kill_stale()

    print("=" * 60)
    if ok:
        log("PASS")
        print("PASS stage1.9 desktop verification")
        return 0
    log("FAIL")
    for r in reason:
        print("  - " + r)
    return 2


if __name__ == "__main__":
    sys.exit(main())
