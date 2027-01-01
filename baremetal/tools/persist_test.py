#!/usr/bin/env python3
"""Fhzfhos 写盘持久化 / 掉电回环自动化（QEMU 无头）。

验证 FAT32 新建 + 追加 + FLUSH 后，数据在"突然掉电并重启"后仍然存在：

  1. 生成一张含 BOOT.CFG(persist=1) 的可写 FAT32 数据盘；
  2. 第一次启动：内核写 PTEST.TXT 首段、追加次段并即时回读，
     串口出现 ``PERSIST WRITE_OK`` 后直接 SIGKILL QEMU（模拟掉电，
     不发 reboot、不走宿主正常关机）；
  3. 第二次用同一张数据盘启动：内核只读校验，出现
     ``PERSIST REBOOT_OK``；
  4. 宿主侧直接解析镜像字节，第三方复核两段数据确实落盘。

依赖：qemu-system-x86_64（仅 Linux/WSL）。离线静态校验见 verify.py，
本测试是其补充的真实驱动 + 跨重启动态验证，不进默认 ``make check``。

用法：
  python3 tools/persist_test.py --img build/fhos.img
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkfat32 import build as build_fat_image  # noqa: E402

NAME = "PTEST.TXT"
SEG1 = b"FHZFHOS-PERSIST-SEG1-0123456789\n"
SEG2 = b"FHZFHOS-PERSIST-SEG2-ABCDEFGHIJ\n"
EXPECT = SEG1 + SEG2

BOOT_CFG = b"gui=0\nmouse=0\npersist=1\n"

QEMU_ARGS_COMMON = [
    "-M", "pc", "-m", "512",
    "-device", "ich9-ahci,id=ahci",
    "-display", "none", "-no-reboot", "-no-shutdown",
]


def log(*a):
    print("[persist]", *a, flush=True)


def fnv1a32(data: bytes) -> int:
    h = 0x811C9DC5
    for b in data:
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def serial_text(path: str) -> bytes:
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        return b""


def wait_marker(serial_path: str, want: bytes, timeout: float, proc,
                fail_markers=(b"PERSIST FAIL",)):
    """等到 want 标记；出现任一 fail_marker 或进程提前退出也立即返回。"""
    deadline = time.time() + timeout
    data = b""
    while time.time() < deadline:
        data = serial_text(serial_path)
        if want in data:
            return True, data
        if any(m in data for m in fail_markers):
            return False, data
        if proc.poll() is not None:
            time.sleep(0.3)
            return False, serial_text(serial_path)
        time.sleep(0.3)
    return False, data


def kill_vm(proc):
    """SIGKILL 整个进程组：模拟掉电，而不是优雅关机。"""
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except Exception:
        try:
            proc.kill()
        except Exception:
            pass
    try:
        proc.wait(timeout=5)
    except Exception:
        pass


def boot_once(qemu, sys_img, data_img, serial_path, timeout, want,
              fail_markers=(b"PERSIST FAIL",)):
    if os.path.exists(serial_path):
        os.remove(serial_path)

    cmd = [qemu] + QEMU_ARGS_COMMON + [
        "-drive", "file=%s,format=raw,if=ide" % sys_img,
        "-drive", "file=%s,if=none,id=hd1,format=raw" % data_img,
        "-device", "ide-hd,drive=hd1,bus=ahci.0",
        "-serial", "file:%s" % serial_path,
    ]
    proc = subprocess.Popen(
        cmd,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        start_new_session=True,
    )
    try:
        return wait_marker(serial_path, want, timeout, proc, fail_markers)
    finally:
        kill_vm(proc)


def extract_crc(data: bytes, phase: bytes):
    m = re.search(phase + rb" size=(\d+) crc=([0-9a-fA-F]{8})", data)
    if not m:
        return None, None
    return int(m.group(1)), int(m.group(2), 16)


def tail(data: bytes, n=1800) -> str:
    return data[-n:].decode("utf-8", errors="replace")


def main() -> int:
    ap = argparse.ArgumentParser(description="Fhzfhos 掉电持久化回环测试")
    ap.add_argument("--img", default="build/fhos.img",
                    help="内核裸磁盘镜像（默认 build/fhos.img）")
    ap.add_argument("--work", default="",
                    help="工作目录（默认临时目录，存放数据盘与串口日志）")
    ap.add_argument("--timeout", type=float, default=50.0,
                    help="单次启动等待标记的秒数（默认 50）")
    ap.add_argument("--qemu", default="",
                    help="qemu-system-x86_64 路径（默认取 QEMU 环境变量/PATH）")
    a = ap.parse_args()

    qemu = a.qemu or os.environ.get("QEMU") or shutil.which("qemu-system-x86_64") \
        or "/usr/bin/qemu-system-x86_64"
    if not (os.path.isfile(qemu) or shutil.which(qemu)):
        log("SKIP: 未找到 qemu-system-x86_64，可用 --qemu 指定路径")
        return 3

    if not os.path.exists(a.img):
        log("FAIL: 系统镜像不存在：%s（先执行 make）" % a.img)
        return 2

    work = a.work or tempfile.mkdtemp(prefix="fhos-persist-")
    os.makedirs(work, exist_ok=True)
    sys_img = os.path.join(work, "sys.img")
    data_img = os.path.join(work, "data.img")
    shutil.copyfile(a.img, sys_img)

    # 干净数据盘：只放 BOOT.CFG，PTEST.TXT 由内核首次启动时创建
    with open(data_img, "wb") as f:
        f.write(build_fat_image(64, [("BOOT.CFG", BOOT_CFG)]))

    expect_crc = fnv1a32(EXPECT)
    log("工作目录 %s" % work)
    log("期望 %s 共 %d 字节，FNV1a crc=%08x" % (NAME, len(EXPECT), expect_crc))

    # ---------- 第一次：写 + 追加 + 即时回读，然后掉电 ----------
    log("第一次启动：write 首段 + append 次段 + 即时回读")
    ok1, log1 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial1.log"), a.timeout,
        b"PERSIST WRITE_OK")
    size1, crc1 = extract_crc(log1, b"PERSIST WRITE_OK")
    if not ok1:
        log("FAIL: 首次启动未得到 PERSIST WRITE_OK")
        print(tail(log1))
        return 2
    log("首次自检通过 size=%s crc=%s" %
        (size1, ("%08x" % crc1) if crc1 is not None else "n/a"))
    if crc1 is not None and crc1 != expect_crc:
        log("FAIL: 首次 crc=%08x 与宿主期望 %08x 不一致" % (crc1, expect_crc))
        return 2

    # ---------- 第二次：掉电重启后只读校验 ----------
    log("已 SIGKILL 模拟掉电；第二次启动同一数据盘校验持久性")
    ok2, log2 = boot_once(
        qemu, sys_img, data_img,
        os.path.join(work, "serial2.log"), a.timeout,
        b"PERSIST REBOOT_OK")
    size2, crc2 = extract_crc(log2, b"PERSIST REBOOT_OK")
    if not ok2:
        log("FAIL: 重启后未得到 PERSIST REBOOT_OK（数据未持久化或读回不一致）")
        print(tail(log2))
        return 2
    log("重启读回通过 size=%s crc=%s" %
        (size2, ("%08x" % crc2) if crc2 is not None else "n/a"))
    if crc2 is not None and crc2 != expect_crc:
        log("FAIL: 重启 crc=%08x 与期望 %08x 不一致" % (crc2, expect_crc))
        return 2

    # ---------- 宿主侧第三方字节复核 ----------
    disk = open(data_img, "rb").read()
    host_seg1 = SEG1 in disk
    host_seg2 = SEG2 in disk
    host_all = EXPECT in disk
    if not (host_seg1 and host_seg2):
        log("FAIL: 宿主解析数据盘未找到完整两段 "
            "(seg1=%s seg2=%s)" % (host_seg1, host_seg2))
        return 2
    log("宿主镜像复核：两段数据均在（连续拼接=%s）" % host_all)

    log("PASS: 写入/追加内容在模拟掉电并重启后完整保留")
    print("=" * 60)
    print("PASS persist power-loss roundtrip")
    return 0


if __name__ == "__main__":
    sys.exit(main())
