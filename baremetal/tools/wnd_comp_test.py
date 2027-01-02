#!/usr/bin/env python3
"""Fhzfhos Stage2.2f1b：PE GDI 重定向到窗口表面 + ReleaseDC 合成验证。

BOOT.CFG: gui=1 / mouse=0 / pewindow=1 / autorun=WND.EXE。
内核先 wm_init() 画桌面，再把 WND.EXE 的 GDI 画到客户区离屏表面，
ReleaseDC 时合成标题栏+外框+客户区。脚本：
  1) 等 WND_READY，断言标题蓝/客户底色/红色块/外框/未被覆盖的任务栏；
  2) 注入空格，等 WND_KEY_OK，断言色块变绿且任务栏仍在；
  3) 注入 q，等进程回收 "finished rc=0"。

用法：
  python3 tools/wnd_comp_test.py --img build/fhos.img --pe build/WND.EXE
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402
from msg_pe_test import (Qemu, kill_stale, read_serial, parse_ppm,  # noqa: E402
                         to_png)

READY = b"WND_READY"
KEYOK = b"WND_KEY_OK"
EXITDONE = b"finished rc=0"
FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable", b"kernel panic", b"PANIC",
                b"wincomp: no 2MB")

# 与 kernel64/wincomp.h、user/wnd_demo.c 对应（截图为 RGB）
X, Y = 232, 118
TITLE_H = 30
CLIENT_OY = Y + TITLE_H          # 客户区屏幕原点 y
BOX_CX, BOX_CY = 96, 144         # 色块中心的客户区坐标

POINTS_RED = [
    ("title-blue", X + 20, Y + 18, (43, 87, 153)),
    ("client-bg",  X + 500, CLIENT_OY + 320, (242, 245, 248)),
    ("red-block",  X + BOX_CX, CLIENT_OY + BOX_CY, (210, 52, 52)),
    ("frame",      X - 1, Y - 1, (32, 40, 48)),
    ("taskbar",    512, 751, (16, 24, 32)),
]
POINTS_GREEN = [
    ("green-block", X + BOX_CX, CLIENT_OY + BOX_CY, (46, 170, 90)),
    ("taskbar",     512, 751, (16, 24, 32)),
]
TOL = 52


def log(*a):
    print("[wnd-test]", *a, flush=True)


def check_points(shot, points, tag, png_path=None):
    if not shot:
        log("FAIL: %s 截图失败" % tag)
        return False
    if png_path:
        to_png(shot, png_path)
    w, h, px = parse_ppm(shot)
    if (w, h) != (1024, 768):
        log("注意：截图尺寸 %dx%d" % (w, h))
    bad = []
    for name, x, y, expect in points:
        off = (y * w + x) * 3
        c = (px[off], px[off + 1], px[off + 2])
        dist = max(abs(c[i] - expect[i]) for i in range(3))
        good = dist <= TOL
        log("  %-12s (%3d,%3d) actual=(%3d,%3d,%3d) expect~%s %s" %
            (name, x, y, c[0], c[1], c[2], expect, "OK" if good else "MISMATCH"))
        if not good:
            bad.append(name)
    if bad:
        log("FAIL[%s]: %s" % (tag, ", ".join(bad)))
        return False
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/WND.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=70.0)
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img) or not os.path.exists(a.pe):
        log("FAIL: 缺系统盘或 WND.EXE")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-wnd-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", b"gui=1\nmouse=0\npewindow=1\nautorun=WND.EXE\n"),
            ("WND.EXE", open(a.pe, "rb").read()),
        ]))

    kill_stale()
    q = Qemu(qemu, sys_img, data_img, work)
    log("启动 QEMU，等待 %s（work=%s）" % (READY.decode(), work))

    tail = b""
    ready = False
    deadline = time.time() + a.timeout
    while time.time() < deadline:
        if q.proc.poll() is not None:
            log("QEMU 提前退出 rc=%s" % q.proc.returncode)
            break
        tail = read_serial(q)
        if READY in tail:
            ready = True
            break
        bad = [m for m in FAIL_MARKERS if m in tail]
        if bad:
            log("FAIL 标记：%s" % bad[0].decode(errors="replace"))
            break
        time.sleep(0.4)

    if not ready:
        log("FAIL: 未收到 %s" % READY.decode())
        sys.stdout.write(tail[-3000:].decode("utf-8", "replace"))
        q.stop(); kill_stale()
        return 2

    time.sleep(0.8)
    try:
        q.connect_monitor()
    except Exception as e:
        log("monitor 连接失败：%s" % e)
        q.stop(); kill_stale()
        return 2

    png_dir = os.path.abspath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"))
    os.makedirs(png_dir, exist_ok=True)
    png_path = os.path.join(png_dir, "wnd-stage22f1b.png")

    shot1 = q.screendump("wnd-red")
    ok1 = check_points(shot1, POINTS_RED, "initial-red", png_path)

    # 注入空格 -> 绿
    q.sendkey("spc")
    keyed = False
    deadline = time.time() + 8
    while time.time() < deadline:
        if KEYOK in read_serial(q):
            keyed = True
            break
        time.sleep(0.2)
    time.sleep(0.5)
    shot2 = q.screendump("wnd-green")
    ok2 = keyed and check_points(shot2, POINTS_GREEN, "after-space-green")
    if not keyed:
        log("FAIL: 未收到 %s" % KEYOK.decode())

    # q 退出 -> 进程回收 rc=0（之后 wm 整屏重绘接管，由 handoff 测试覆盖）
    q.sendkey("q")
    exited = False
    deadline = time.time() + 10
    while time.time() < deadline:
        if EXITDONE in read_serial(q):
            exited = True
            break
        time.sleep(0.3)
    if not exited:
        log("FAIL: 未观察到 WND.EXE 回收 %s" % EXITDONE.decode())

    q.stop(); kill_stale()

    if ok1 and ok2 and exited:
        log("PASS: PE GDI 已重定向进窗口表面并合成；空格翻转、q 退出回收正常")
        print("=" * 60)
        print("PASS PE window offscreen-surface composition (Stage2.2f1b)")
        print("截图：%s" % png_path)
        return 0

    log("FAIL: ok1=%s ok2=%s exited=%s；截图 %s" % (ok1, ok2, exited, png_path))
    return 2


if __name__ == "__main__":
    sys.exit(main())
