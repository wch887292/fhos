#!/usr/bin/env python3
"""Fhzfhos Stage2.2c：GetMessageA 阻塞消息循环自动化验证。

与 input_pe_test 的区别：PE 不直接轮询 73 号，而是调用 fhcrt 导出的
GetMessageA（内部走 74 号 SYS_INPUT_WAIT 阻塞等待）。脚本在收到
MSG_READY 后故意延迟一段时间再注入空格，验证"无消息时阻塞、按键后唤醒"，
并做红->绿->红像素采样与串口计数。

用法：
  python3 tools/msg_pe_test.py --img build/fhos.img --pe build/MSG.EXE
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
RED = (200, 40, 40)
GREEN = (40, 160, 70)

FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable")

READY = b"MSG_READY"
KEYOK = b"MSG_KEY_OK"


def log(*a):
    print("[msg-test]", *a, flush=True)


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


def wait_count(q, want, deadline_s):
    end = time.time() + deadline_s
    while time.time() < end:
        if q.proc.poll() is not None:
            return False, "QEMU 提前退出 rc=%s" % q.proc.returncode
        tail = read_serial(q)
        bad = [m for m in FAIL_MARKERS if m in tail]
        if bad:
            return False, "FAIL 标记：%s" % bad[0].decode(errors="replace")
        if tail.count(KEYOK) >= want:
            return True, tail
        time.sleep(0.3)
    return False, "等待第 %d 次 %s 超时" % (want, KEYOK.decode())


def parse_ppm(path):
    data = open(path, "rb").read()
    assert data[:2] == b"P6", "not P6: %r" % data[:16]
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


def to_png(ppm_path, png_path):
    try:
        from PIL import Image
        w, h, raw = parse_ppm(ppm_path)
        Image.frombytes("RGB", (w, h), raw).save(png_path)
    except Exception as e:
        log("PNG 转换跳过（%s）" % e)


def sample(q, tag, expect, tol, png_out=None):
    path = q.screendump(tag)
    if not path:
        log("  截图 %s 失败" % tag)
        return False
    if png_out:
        to_png(path, png_out)
    w, h, px = parse_ppm(path)
    if (w, h) != (W, H):
        log("  注意：截图尺寸 %dx%d" % (w, h))
    c = pixel_at(px, w, BOX_X, BOX_Y)
    dist = max(abs(c[i] - expect[i]) for i in range(3))
    good = dist <= tol
    log("  块中心 actual=(%3d,%3d,%3d) expect~%s %s" %
        (c[0], c[1], c[2], expect, "OK" if good else "MISMATCH"))
    return good


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/MSG.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=70.0)
    ap.add_argument("--delay", type=float, default=1.5,
                    help="READY 后延迟多少秒再注入，验证阻塞等待")
    ap.add_argument("--tol", type=int, default=48)
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img) or not os.path.exists(a.pe):
        log("FAIL: 缺系统盘或 MSG.EXE")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-msg-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", b"gui=1\nmouse=0\nautorun=MSG.EXE\n"),
            ("MSG.EXE", open(a.pe, "rb").read()),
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
        time.sleep(0.5)

    if not ready:
        log("FAIL: 未收到 %s" % READY.decode())
        sys.stdout.write(tail[-3000:].decode("utf-8", "replace"))
        q.stop()
        return 2

    # 延迟期间不应有任何按键完成标记（GetMessage 阻塞中）
    time.sleep(a.delay)
    before = read_serial(q).count(KEYOK)
    if before != 0:
        log("FAIL: 注入前出现 %d 次按键标记（不应有输入）" % before)
        q.stop(); kill_stale()
        return 2

    try:
        q.connect_monitor()
    except Exception as e:
        log("monitor 连接失败：%s" % e)
        q.stop()
        return 2

    png_dir = os.path.abspath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"))
    os.makedirs(png_dir, exist_ok=True)
    png0 = os.path.join(png_dir, "msg-stage22c-0.png")
    png1 = os.path.join(png_dir, "msg-stage22c-1.png")
    png2 = os.path.join(png_dir, "msg-stage22c-2.png")

    failures = []
    log("初始红块：")
    if not sample(q, "init", RED, a.tol, png0):
        failures.append("init-red")

    log("延迟 %.1fs 后第 1 次空格（验证阻塞唤醒），应翻绿：" % a.delay)
    q.sendkey("spc")
    ok, info = wait_count(q, 1, 15)
    if not ok:
        log("FAIL: %s" % info)
        sys.stdout.write(read_serial(q)[-2000:].decode("utf-8", "replace"))
        q.stop(); kill_stale()
        return 2
    time.sleep(0.4)
    if not sample(q, "green", GREEN, a.tol, png1):
        failures.append("space-green")

    log("第 2 次空格，应翻回红：")
    q.sendkey("spc")
    ok, info = wait_count(q, 2, 15)
    if not ok:
        log("FAIL: %s" % info)
        q.stop(); kill_stale()
        return 2
    time.sleep(0.4)
    if not sample(q, "red2", RED, a.tol, png2):
        failures.append("space-red")

    q.stop()
    kill_stale()

    if failures:
        log("FAIL: %s" % ", ".join(failures))
        return 2

    log("PASS: GetMessageA 阻塞等待被空格唤醒，红->绿->红，计数 2 次")
    print("=" * 60)
    print("PASS user-mode blocking message loop (GetMessageA/74 INPUT_WAIT)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
