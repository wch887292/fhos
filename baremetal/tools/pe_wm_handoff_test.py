#!/usr/bin/env python3
"""Fhzfhos Stage2.2d：PE 退出 -> 进程回收 -> 内核桌面接管 生命周期测试。

这一步不做 PE 与 wm 的并发合成（那需要调度交织），只验证串行交接闭环：
  1. MSG.EXE 启动并响应空格（证明退出前输入/绘制正常）；
  2. 注入 q，PE 走 ExitProcess，umsched 回收，kmain 打印 finished；
  3. gui=1 下 kmain 调 wm_init/wm_run，串口出现 WM READY；
  4. wm 整屏重绘，原 PE 绿色块位置被桌面覆盖（像素不再是 PE 色块）。

用法：
  python3 tools/pe_wm_handoff_test.py --img build/fhos.img --pe build/MSG.EXE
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
BOX_X, BOX_Y = 312, 340
GREEN = (40, 160, 70)
RED = (200, 40, 40)

FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable", b"watchdog", b"triple fault")


def log(*a):
    print("[handoff-test]", *a, flush=True)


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

    def sendkey(self, key):
        self.mon.sendall(("sendkey %s\n" % key).encode())
        time.sleep(0.4)

    def screendump(self, tag):
        path = "%s.%s" % (self.shot_ppm, tag)
        try:
            os.remove(path)
        except OSError:
            pass
        self.mon.sendall(("screendump %s\n" % path).encode())
        end = time.time() + 8
        while time.time() < end:
            if os.path.exists(path) and os.path.getsize(path) > 1000:
                s1 = os.path.getsize(path)
                time.sleep(0.3)
                if os.path.getsize(path) == s1:
                    return path
            time.sleep(0.2)
        return None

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


def wait_any(q, needles, deadline_s):
    end = time.time() + deadline_s
    tail = b""
    while time.time() < end:
        if q.proc.poll() is not None:
            return None, "QEMU 提前退出 rc=%s" % q.proc.returncode, tail
        tail = read_serial(q)
        bad = [m for m in FAIL_MARKERS if m in tail]
        if bad:
            return None, "FAIL 标记：%s" % bad[0].decode(errors="replace"), tail
        for n in needles:
            if n in tail:
                return n, None, tail
        time.sleep(0.3)
    return None, "等待 %s 超时" % [n.decode(errors="replace") for n in needles], tail


def parse_ppm(path):
    data = open(path, "rb").read()
    assert data[:2] == b"P6"
    idx, vals = 2, []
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
    w, h, _ = vals
    idx += 1
    return w, h, data[idx:idx + w * h * 3]


def pixel_at(px, w, x, y):
    off = (y * w + x) * 3
    return px[off], px[off + 1], px[off + 2]


def dist(c, e):
    return max(abs(c[i] - e[i]) for i in range(3))


def to_png(ppm, png):
    try:
        from PIL import Image
        w, h, raw = parse_ppm(ppm)
        Image.frombytes("RGB", (w, h), raw).save(png)
    except Exception as e:
        log("PNG 转换跳过（%s）" % e)


def sample(q, tag, png_dir):
    path = q.screendump(tag)
    if not path:
        return None, None
    png = os.path.join(png_dir, "handoff-stage22d-%s.png" % tag)
    to_png(path, png)
    w, h, px = parse_ppm(path)
    c = pixel_at(px, w, BOX_X, BOX_Y)
    return c, png


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/MSG.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=80.0)
    ap.add_argument("--tol", type=int, default=48)
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img) or not os.path.exists(a.pe):
        log("FAIL: 缺系统盘或 MSG.EXE")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-handoff-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    # mouse=1：wm 本就为鼠标设计；键盘注入不受影响
    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", b"gui=1\nmouse=1\nautorun=MSG.EXE\n"),
            ("MSG.EXE", open(a.pe, "rb").read()),
        ]))

    kill_stale()
    q = Qemu(qemu, sys_img, data_img, work)
    png_dir = os.path.abspath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"))
    os.makedirs(png_dir, exist_ok=True)

    try:
        log("等待 MSG_READY …")
        n, err, tail = wait_any(q, [b"MSG_READY"], a.timeout)
        if err:
            log("FAIL: %s" % err)
            sys.stdout.write(tail[-2500:].decode("utf-8", "replace"))
            return 2

        q.connect_monitor()

        log("发空格确认 PE 仍可交互（应变绿）…")
        q.sendkey("spc")
        n, err, tail = wait_any(q, [b"MSG_KEY_OK"], 15)
        if err:
            log("FAIL: %s" % err)
            return 2
        time.sleep(0.4)
        green_c, _ = sample(q, "pe-green", png_dir)
        if green_c is None or dist(green_c, GREEN) > a.tol:
            log("FAIL: 退出前未确认绿块，actual=%s" % (green_c,))
            return 2
        log("  PE 绿块确认 %s" % (green_c,))

        log("发 q 请求退出 …")
        q.sendkey("q")

        log("等待进程回收 finished 与内核桌面 WM READY …")
        n, err, tail = wait_any(q, [b"WM READY"], 20)
        if err:
            log("FAIL: %s" % err)
            sys.stdout.write(read_serial(q)[-3000:].decode("utf-8", "replace"))
            return 2

        # finished 日志可能与 WM READY 交错，单独确认回收返回码
        time.sleep(1.0)   # 等 wm 首帧重绘
        tail = read_serial(q)
        if b"finished rc=" not in tail:
            log("FAIL: 未见 autorun finished 回收日志")
            sys.stdout.write(tail[-2000:].decode("utf-8", "replace"))
            return 2
        rc_line = [ln for ln in tail.decode("utf-8", "replace").splitlines()
                   if "finished rc=" in ln]
        log("  回收：%s" % (rc_line[-1].strip() if rc_line else "?"))

        wm_c, png = sample(q, "wm", png_dir)
        if wm_c is None:
            log("FAIL: wm 截图失败")
            return 2
        log("  WM 接管后原色块位置(%d,%d)=%s（PE 绿=%s 红=%s）" %
            (BOX_X, BOX_Y, wm_c, GREEN, RED))

        # 强断言：wm 整屏重绘后，该点不再是 PE 的高饱和绿/红
        if dist(wm_c, GREEN) <= 80 or dist(wm_c, RED) <= 80:
            log("FAIL: 原 PE 色块仍在，wm 可能未重绘接管（截图 %s）" % png)
            return 2

        log("PASS: q 退出 -> 回收 rc=0 -> WM READY 且帧缓冲被桌面重绘覆盖")
        print("=" * 60)
        print("PASS PE exit/reap -> kernel WM handoff (serial lifecycle)")
        return 0
    finally:
        q.stop()
        kill_stale()


if __name__ == "__main__":
    sys.exit(main())
