#!/usr/bin/env python3
"""Fhzfhos Stage2.2e：完整键盘消息 + 可编辑文本框自动化验证。

覆盖：
  1. 普通字符 -> WM_CHAR 插入；
  2. Backspace（0x0E）删光标左侧；
  3. 方向键 Left（E0 扩展前缀）-> WM_KEYDOWN/VK_LEFT 移动光标，
     在中间插入字符；
  4. 回车（0x1C，内核映射为 \\n）提交，串口打印 EDIT_RESULT:<文本>；
  5. Esc 退出（EDIT_EXIT）。

序列 A：a b c Backspace d Enter  => abd
序列 B：a c Left b Enter         => abc（验证 E0 方向键与光标插入）

用法：
  python3 tools/edit_pe_test.py --img build/fhos.img --pe build/EDIT.EXE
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
from msg_pe_test import Qemu, kill_stale, read_serial, to_png  # noqa: E402

READY = b"EDIT_READY"
EXIT = b"EDIT_EXIT"
FAIL_MARKERS = (b"UNRESOLVED import", b"load FAILED", b"gfx_init failed",
                b"framebuffer unavailable", b"kernel panic", b"PANIC")


def log(*a):
    print("[edit-test]", *a, flush=True)


def send(q, key, gap=0.22):
    q.mon.sendall(("sendkey %s\n" % key).encode())
    time.sleep(gap)


def wait_text(q, needle, timeout, start=0):
    """在串口新增内容里等待完整子串；返回 (ok, tail, end_offset)。"""
    end = time.time() + timeout
    tail = b""
    while time.time() < end:
        if q.proc.poll() is not None:
            return False, read_serial(q), start
        tail = read_serial(q)
        bad = [m for m in FAIL_MARKERS if m in tail]
        if bad:
            log("FAIL 标记：%s" % bad[0].decode(errors="replace"))
            return False, tail, start
        window = tail[start:] if start < len(tail) else tail
        if needle in window:
            return True, tail, len(tail)
        time.sleep(0.25)
    return False, tail, len(tail)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--img", default="build/fhos.img")
    ap.add_argument("--pe", default="build/EDIT.EXE")
    ap.add_argument("--work", default="")
    ap.add_argument("--timeout", type=float, default=70.0)
    a = ap.parse_args()

    qemu = shutil.which("qemu-system-x86_64") or "/usr/bin/qemu-system-x86_64"
    if not os.path.exists(a.img) or not os.path.exists(a.pe):
        log("FAIL: 缺系统盘或 EDIT.EXE")
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-edit-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [
            ("BOOT.CFG", b"gui=1\nmouse=0\nautorun=EDIT.EXE\n"),
            ("EDIT.EXE", open(a.pe, "rb").read()),
        ]))

    kill_stale()
    q = Qemu(qemu, sys_img, data_img, work)
    log("启动 QEMU，等待 %s（work=%s）" % (READY.decode(), work))

    ok, tail, _ = wait_text(q, READY, a.timeout)
    if not ok:
        log("FAIL: 未收到 %s" % READY.decode())
        sys.stdout.write(tail[-3000:].decode("utf-8", "replace"))
        q.stop(); kill_stale()
        return 2

    try:
        q.connect_monitor()
    except Exception as e:
        log("monitor 连接失败：%s" % e)
        q.stop(); kill_stale()
        return 2

    png_dir = os.path.abspath(os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "build"))
    os.makedirs(png_dir, exist_ok=True)

    failures = []

    # ---- 序列 A：abc 退格 -> ab，再 d => abd，回车提交 ----
    log("序列A: a b c Backspace d Enter，期望 EDIT_RESULT:abd")
    for k in ("a", "b", "c", "backspace", "d", "ret"):
        send(q, k)

    ok, tail, off_a = wait_text(q, b"EDIT_RESULT:abd", 15)
    if not ok:
        log("FAIL: 未等到 EDIT_RESULT:abd")
        sys.stdout.write(tail[-2500:].decode("utf-8", "replace"))
        failures.append("seq-abd")
    else:
        log("  序列A PASS（退格 + 追加 + 回车提交）")

    time.sleep(0.6)
    shot_a = q.screendump("after-abd")
    if shot_a:
        to_png(shot_a, os.path.join(png_dir, "edit-stage22e-abd.png"))

    # ---- 序列 B：a c Left b => 光标插到中间 => abc ----
    if not failures:
        log("序列B: a c Left b Enter，期望 EDIT_RESULT:abc（E0 方向键）")
        base = len(read_serial(q))
        for k in ("a", "c", "left", "b", "ret"):
            send(q, k)

        ok, tail, _ = wait_text(q, b"EDIT_RESULT:abc", 15, start=base)
        if not ok:
            log("FAIL: 未等到 EDIT_RESULT:abc")
            sys.stdout.write(tail[-2500:].decode("utf-8", "replace"))
            failures.append("seq-abc-insert")
        else:
            log("  序列B PASS（E0 左方向键移动光标 + 中间插入）")

        time.sleep(0.6)
        shot_b = q.screendump("after-abc")
        if shot_b:
            to_png(shot_b, os.path.join(png_dir, "edit-stage22e-abc.png"))

    # ---- Esc 退出 ----
    log("Esc 退出，期望 %s" % EXIT.decode())
    send(q, "esc", 0.3)
    ok, tail, _ = wait_text(q, EXIT, 10)
    if not ok:
        log("FAIL: 未收到 EDIT_EXIT")
        failures.append("esc-exit")
    else:
        log("  Esc 退出 PASS")

    time.sleep(1.0)
    shot_end = q.screendump("end")
    if shot_end:
        to_png(shot_end, os.path.join(png_dir, "edit-stage22e-end.png"))

    q.stop()
    kill_stale()

    if failures:
        log("FAIL: %s" % ", ".join(failures))
        return 2

    log("PASS: 打字/退格/E0方向键/光标插入/回车提交/Esc 退出全部正确")
    print("=" * 60)
    print("PASS user-mode text editing with full VK/E0 keyboard (Stage2.2e)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
