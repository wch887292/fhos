#!/usr/bin/env python3
"""Fhzfhos Stage2.2f1：离屏表面 + wm 桌面合成自动化验证。

BOOT.CFG surfdemo=1 时，内核先 wm_init() 画真桌面，再把一张离屏 surf
（模拟未来 PE 客户区）blit 到固定窗口。脚本等待 SURF_DEMO_READY 后截图，
采样：窗口标题蓝、客户区白、红/绿色块，以及底部未被覆盖的任务栏，
证明"桌面 + 外部像素表面"同屏合成且 blit 颜色/位置正确。

用法：
  python3 tools/surf_comp_test.py --img build/fhos.img
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402
from msg_pe_test import Qemu, kill_stale, read_serial, parse_ppm, to_png  # noqa: E402

READY = b"SURF_DEMO_READY"
FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable", b"kernel panic", b"PANIC",
                b"SURF_DEMO_FAIL")

# 与 kmain64.c run_surf_demo 的布局/GFX_* 颜色对应（截图为 RGB）
WX, WY = 212, 140
POINTS = [
    ("title-blue",  WX + 20,  WY + 16,  (48, 96, 224)),
    ("client-white", WX + 500, WY + 300, (255, 255, 255)),
    ("red-block",   WX + 40,  WY + 170, (224, 48, 48)),
    ("green-block", WX + 210, WY + 170, (48, 192, 80)),
    ("taskbar",     512, 751, (16, 24, 32)),
]
TOL = 48


def log(*a):
    print("[surf-test]", *a, flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=60.0)
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img):
        log("FAIL: 缺系统盘")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-surf-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", b"gui=1\nmouse=0\nsurfdemo=1\n"),
        ]))

    kill_stale()
    q = Qemu(qemu, sys_img, data_img, work)
    log("启动 QEMU，等待 %s（work=%s）" % (READY.decode(), work))

    ready = False
    tail = b""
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

    # 给 blit/光标一点落地时间
    time.sleep(0.8)
    try:
        q.connect_monitor()
    except Exception as e:
        log("monitor 连接失败：%s" % e)
        q.stop(); kill_stale()
        return 2
    shot = q.screendump("surf")
    q.stop(); kill_stale()

    if not shot:
        log("FAIL: 截图失败")
        return 2

    png_dir = os.path.abspath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"))
    os.makedirs(png_dir, exist_ok=True)
    png_path = os.path.join(png_dir, "surf-stage22f1.png")
    to_png(shot, png_path)

    w, h, px = parse_ppm(shot)
    if (w, h) != (1024, 768):
        log("注意：截图尺寸 %dx%d" % (w, h))

    failures = []
    for name, x, y, expect in POINTS:
        off = (y * w + x) * 3
        c = (px[off], px[off + 1], px[off + 2])
        dist = max(abs(c[i] - expect[i]) for i in range(3))
        good = dist <= TOL
        log("  %-13s (%3d,%3d) actual=(%3d,%3d,%3d) expect~%s %s" %
            (name, x, y, c[0], c[1], c[2], expect, "OK" if good else "MISMATCH"))
        if not good:
            failures.append(name)

    if failures:
        log("FAIL: %s；截图 %s" % (", ".join(failures), png_path))
        return 2

    log("PASS: wm 桌面与离屏 PE 表面同屏合成（标题/客户/色块/任务栏采样全中）")
    print("=" * 60)
    print("PASS offscreen surface compositor blit on WM desktop (Stage2.2f1)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
