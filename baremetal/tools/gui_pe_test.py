#!/usr/bin/env python3
"""Fhzfhos Stage2.2a：GUI PE 帧缓冲绘制自动化验证。

流程：
  1. 造数据盘：BOOT.CFG 设 gui=1、mouse=0、autorun=GUI.EXE，放入 PE；
  2. 启动 QEMU，内核在 autorun 前 modeset，GUI.EXE 经 user32/gdi32 stub
     画一个窗口，串口输出 GUI_DRAW_OK 后 Sleep 保活；
  3. 通过 QEMU monitor screendump 抓屏（PPM），在标题栏/客户区/标识色块/
     桌面等采样点核对颜色，保存 PNG 供人工查看；
  4. 结束虚拟机。

用法：
  python3 tools/gui_pe_test.py --img build/fhos.img --pe build/GUI.EXE
"""
import argparse
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402

W, H = 1024, 768

# 与 user/gui_demo.c 中布局/COLORREF 对应（帧缓冲为 RGB）。
# (名称, x, y, 期望 (R,G,B))
SAMPLES = [
    ("desktop",   20,  20,  (58, 110, 165)),
    ("titlebar",  430, 167, (20, 60, 120)),    # WX+198, WY+17
    ("client",    532, 272, (245, 245, 245)),  # WX+300, WY+122
    ("red-block", 287, 325, (200, 40, 40)),    # WX+55,  WY+175
    ("green-block", 371, 325, (40, 160, 70)),  # WX+139, WY+175
]

FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable")


def log(*a):
    print("[gui-test]", *a, flush=True)


def kill_stale():
    subprocess.run(["pkill", "-x", "qemu-system-x86"], check=False)
    time.sleep(0.5)


class Qemu:
    def __init__(self, qemu, sysimg, datimg, work):
        self.serial = os.path.join(work, "serial.log")
        self.shot_ppm = os.path.join(work, "screen.ppm")
        self.sock_path = os.path.join(work, "mon.sock")
        for p in (self.serial, self.shot_ppm, self.sock_path):
            try:
                os.remove(p)
            except OSError:
                pass
        self.proc = subprocess.Popen([
            qemu, "-M", "pc", "-m", "512",
            "-drive", "file=%s,format=raw,if=ide" % sysimg,
            "-device", "ich9-ahci,id=ahci",
            "-drive", "file=%s,if=none,id=hd1,format=raw" % datimg,
            "-device", "ide-hd,drive=hd1,bus=ahci.0",
            "-serial", "file:%s" % self.serial,
            "-monitor", "unix:%s,server,nowait" % self.sock_path,
            "-display", "none", "-no-reboot", "-no-shutdown",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
           start_new_session=True)
        self.mon = None

    def connect_monitor(self, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.connect(self.sock_path)
                s.settimeout(5)
                time.sleep(0.3)
                try:
                    s.recv(4096)
                except OSError:
                    pass
                self.mon = s
                return
            except OSError:
                time.sleep(0.3)
        raise RuntimeError("monitor connect failed")

    def screendump(self):
        # QEMU screendump 支持 ppm；路径用单引号包裹
        cmd = "screendump %s\n" % self.shot_ppm
        self.mon.sendall(cmd.encode())
        end = time.time() + 8
        while time.time() < end:
            if os.path.exists(self.shot_ppm) and os.path.getsize(self.shot_ppm) > 1000:
                # 等文件大小稳定
                s1 = os.path.getsize(self.shot_ppm)
                time.sleep(0.3)
                if os.path.getsize(self.shot_ppm) == s1:
                    return True
            time.sleep(0.2)
        return False

    def stop(self):
        try:
            if self.mon:
                self.mon.close()
        except OSError:
            pass
        try:
            self.proc.kill()
            self.proc.wait(timeout=5)
        except Exception:
            try:
                os.killpg(self.proc.pid, 9)
            except Exception:
                pass


def read_serial(q):
    try:
        with open(q.serial, "rb") as f:
            return f.read()
    except OSError:
        return b""


def parse_ppm(path):
    """解析 QEMU P6 PPM，返回 (w,h,rgb_bytes)。"""
    data = open(path, "rb").read()
    assert data[:2] == b"P6", "not a binary PPM: %r" % data[:16]
    idx = 2
    vals = []
    # 解析三个 token（宽 高 最大值），跳过 # 注释
    while len(vals) < 3:
        while idx < len(data) and data[idx] in b" \t\r\n":
            idx += 1
        if data[idx:idx + 1] == b"#":
            while idx < len(data) and data[idx] not in b"\r\n":
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b" \t\r\n":
            idx += 1
        vals.append(int(data[start:idx]))
    w, h, maxv = vals
    idx += 1  # 单空白符后即像素
    px = data[idx:idx + w * h * 3]
    return w, h, px


def pixel_at(px, w, x, y):
    off = (y * w + x) * 3
    return px[off], px[off + 1], px[off + 2]


def to_png(ppm_path, png_path):
    try:
        from PIL import Image
        w, h, raw = parse_ppm(ppm_path)
        img = Image.frombytes("RGB", (w, h), raw)
        img.save(png_path)
        return True
    except Exception as e:  # 没 PIL 就保留 PPM
        log("PNG 转换跳过（%s），保留 PPM" % e)
        return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/GUI.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=70.0)
    ap.add_argument("--tol", type=int, default=48, help="单通道颜色容差")
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img) or not os.path.exists(a.pe):
        log("FAIL: 缺系统盘或 PE（先 make / make build/GUI.EXE）")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-gui-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    boot_cfg = b"gui=1\nmouse=0\nautorun=GUI.EXE\n"
    pe_bytes = open(a.pe, "rb").read()
    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", boot_cfg),
            ("GUI.EXE", pe_bytes),
        ]))

    kill_stale()
    q = Qemu(qemu, sys_img, data_img, work)
    log("启动 QEMU，等待 GUI_DRAW_OK（work=%s）" % work)
    q.proc.start_new_session = True

    ok = False
    deadline = time.time() + a.timeout
    tail = b""
    while time.time() < deadline:
        if q.proc.poll() is not None:
            log("QEMU 提前退出 rc=%s" % q.proc.returncode)
            break
        tail = read_serial(q)
        if b"GUI_DRAW_OK" in tail:
            ok = True
            break
        bad = [m for m in FAIL_MARKERS if m in tail]
        if bad:
            log("FAIL 标记：%s" % bad[0].decode(errors="replace"))
            break
        time.sleep(0.5)

    if not ok:
        log("FAIL: 未收到 GUI_DRAW_OK")
        sys.stdout.write(tail[-3000:].decode("utf-8", "replace"))
        q.stop()
        return 2

    log("PE 报告绘制完成，连接 monitor 截图…")
    try:
        q.connect_monitor()
    except Exception as e:
        log("monitor 连接失败：%s" % e)
        q.stop()
        return 2

    if not q.screendump():
        log("FAIL: screendump 未生成图片")
        q.stop()
        return 2

    png = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "..", "build", "gui-stage22.png")
    png = os.path.abspath(png)
    os.makedirs(os.path.dirname(png), exist_ok=True)
    to_png(q.shot_ppm, png)
    # 同时把 ppm 复制到工作目录留存
    log("截图：%s" % (png if os.path.exists(png) else q.shot_ppm))

    w, h, px = parse_ppm(q.shot_ppm)
    if (w, h) != (W, H):
        log("注意：截图尺寸 %dx%d（预期 %dx%d），采样坐标可能偏移" % (w, h, W, H))

    failures = []
    for name, x, y, expect in SAMPLES:
        r, g, b = pixel_at(px, w, x, y)
        dist = max(abs(r - expect[0]), abs(g - expect[1]), abs(b - expect[2]))
        good = dist <= a.tol
        log("  %-11s (%3d,%3d) actual=(%3d,%3d,%3d) expect~%s %s" %
            (name, x, y, r, g, b, expect, "OK" if good else "MISMATCH"))
        if not good:
            failures.append(name)

    q.stop()
    kill_stale()

    if failures:
        log("FAIL: 颜色采样不符：%s（可能是 COLORREF 通道顺序或布局偏移）" %
            ", ".join(failures))
        return 2

    log("PASS: GUI PE 经 GDI stub 绘制的窗口在帧缓冲中可见（5 个采样点全中）")
    print("=" * 60)
    print("PASS GUI PE framebuffer render + screendump verification")
    return 0


if __name__ == "__main__":
    sys.exit(main())
